// ============================================================================================
// cli_options.hpp — command-line contract for the native Cryo Studio shell.
//
// Keep parsing independent of window_app.cpp's Vulkan/ImGui bootstrap so every headless validation
// flag can be exercised without linking or starting a window. `headless_dispatch.cpp` owns
// first-match command precedence; this module only translates argv into data.
// ============================================================================================
#pragma once

#include <optional>
#include <string>

#include "workshop_cli.hpp"

namespace cryostudio {

/// E18 2E.7: the operand of --sweep FIELD,FROM,TO,N, checked for shape only. The field name, the
/// point count range and the value domain are checked by the sweep command (sweep_cli.cpp)
/// against sweep_runner's rules, before any solve.
struct SweepOption {
  std::string field;  ///< sweep_runner's sweepFieldName, e.g. heatLoad, condenserInletT.
  double from{0};     ///< SI, finite.
  double to{0};       ///< SI, finite.
  int points{0};      ///< N, a non-negative integer.
};

/// E19 run window (lead rulings 30, 41): the operand of --plate-cancel-probe, a headless measure
/// of how long the worker takes to stop a plate-auto, coupled, loop or transient job. One
/// trigger, optionally followed by ",destroy" (destroy the SolverThread at the trigger instead of
/// calling requestPlateCancel, or requestTransientCancel for a march).
struct PlateCancelProbe {
  enum class Trigger {
    Fraction,  ///< fraction:<f>: the first poll whose solve fraction is at least f (f >= 0).
    Note,      ///< note:<text>: the first poll whose progress note contains the text.
    Ms,        ///< ms:<n>: n milliseconds after the submit (n >= 0).
  };
  Trigger trigger{Trigger::Fraction};
  double fraction{0};
  std::string note;
  int ms{0};
  bool destroy{false};
  std::string text;  ///< the operand as given, printed on the trigger line.
};

struct PlatePowerTarget {
  std::string label;
  double junctionC;
};

struct Options {
  std::string parseError;     ///< Invalid strict option; main reports it and exits 2.
  int cpuThreads{0};          ///< --cpu-threads 0..256; 0 selects automatic CPU solver width.
  bool frameLimited{false};   ///< --frames was supplied (windowed render-loop verification).
  int frames{0};              ///< --frames N, clamped to non-negative.
  std::string stateDir;       ///< --state-dir <dir>, UTF-8 window-session override.
  std::string dumpFieldPath;  ///< --dump-field <bmp>
  std::string dump3dPath;     ///< --dump-3d <bmp>
  std::string openPath;       ///< --open <design.json>
  std::string meshPath;       ///< --mesh <stl>, legacy raw geometry override.
  bool solveAsync{false};     ///< --solve-async, legacy SolverThread self-test.
  bool printCredits{false};   ///< --credits
  double camAz{35.0};         ///< --cam <az> <el>
  double camEl{33.0};
  std::string saveRtIn;       ///< --save-roundtrip input path.
  std::string saveRtOut;      ///< --save-roundtrip output path.
  std::string loadDemo;       ///< --load-demo <id>
  bool runCycle{false};       ///< --run-cycle
  std::string dumpResultsJson;  ///< --dump-results-json <path>
  std::string checkGolden;      ///< --check-golden <expected.json>
  std::string checkSpec;        ///< --check-spec <case.json>
  std::string demoRun;          ///< --demo-run <id>, windowed solved-results staging.
  std::string dumpGraphLayout;  ///< --dump-graph-layout <path>
  std::string checkLayout;      ///< --check-layout <expected.json>
  std::string selectNode;       ///< --select <node-id>, windowed review staging.
  bool plateUseSample{false};   ///< --plate-use-sample
  bool runPlateHeadless{false}; ///< --run-plate
  std::string dumpPlateJson;    ///< --dump-plate-json <path>
  bool checkInputVsLower{false};  ///< --check-input-vs-lower
  bool plateAsync{false};         ///< --plate-async
  /// --plate-cancel-probe <trigger>[,destroy] (E19, rulings 30 and 41): with --run-plate,
  /// --run-plate-loop or --run-transient, skip the synchronous run, submit it to a SolverThread
  /// as a tokened job of the window's lane for its kind (plate-auto, coupled, loop or transient)
  /// and stop it at the trigger. Absent when the flag is absent.
  std::optional<PlateCancelProbe> plateCancelProbe;
  bool plateCoupled{false};       ///< --plate-coupled (v0.5 coupled solve-for-power, D-V5-6)
  std::optional<PlatePowerTarget> plateSolveFor;  ///< --plate-solve-for LABEL:TJC (TJ in °C).
  bool runPlateLoop{false};       ///< --run-plate-loop (E13/P2 loop of plates, D-E13-17)
  /// --apply-loop-to-evaporator (E15/M3, D-E15-10): after --run-plate-loop, apply the secondary
  /// result into the Builder's Evaporator part, re-solve the cycle and check the energy invariant
  /// across the seam (exit 1 on a miss).
  bool applyLoopToEvaporator{false};
  std::string dumpPlateLoopJson;  ///< --dump-plate-loop-json <path> (canonical loop spec + result)
  std::string plateBackend;       ///< --plate-backend <cpu|gpu>
  std::string plateDevice;        ///< --plate-device <Vulkan device UUID> implies GPU.
  bool listPlateDevices{false};   ///< --list-plate-devices prints eligible compute devices.
  bool runTransient{false};       ///< --run-transient (E9/α forward transient march)
  std::string dumpTransientJson;  ///< --dump-transient-json <path> (canonical scalar/probe/hash dump)
  double transientDurationS{0};   ///< --transient-duration <s> (spec fallback when the design has none)
  double transientDtMaxS{0};      ///< --transient-dtmax <s> (spec fallback)
  bool transientGamma{false};     ///< --transient-gamma (E9/γ: enable the EXPERIMENTAL flag, default knobs)
  bool openTransient{false};      ///< --open-transient (E9/α windowed staging: transient window open)
  bool checkTransientGoldens{false};  ///< --check-transient-goldens (plate-e9-* family gate)
  bool genTransientGoldens{false};    ///< --gen-transient-goldens (write MISSING expected only)
  bool checkSlhxValidation{false};    ///< --check-slhx-validation (E10β fail-closed SLHX gate)
  std::string checkCoolantTableIn;    ///< --check-coolant-table <fluid.json> <out.json> (E15/M0 property-source gate)
  std::string checkCoolantTableOut;
  std::string plateDemo;          ///< --plate-demo <design.json>, windowed staging.
  int view3d{0};                  ///< --view3d <layers>; -1 means full solid.
  std::string importStl;          ///< --import-stl <stl>, app import pipeline.
  bool acceptLegacyBindings{false};  ///< --accept-legacy-bindings: explicitly adopt saved indices on first STL migration.
  std::string savePlateProject;   ///< --save-plate-project <path>: save embedded geometry after import, then exit unless solving requested.
  std::string checkPlateMesh;     ///< --check-plate-mesh <WxDxH,tol>
  workshop::WorkshopCliOptions ws;  ///< Workshop-specific flag family.
  bool wsSmoke{false};              ///< --ws-smoke
  bool surfaceSmoke{false};         ///< --surface-smoke, persistent Plate Lab GPU renderer gate.
  bool previewBenchmark{false};     ///< --plate-preview-benchmark, CPU/GPU orbit timing and upload counters.
  /// Hidden --simulate-close-at N (E17 1A.2): under --frames, raise a window close request once N
  /// frames have been presented, so the save-prompt interception runs without a human. N is an
  /// integer >= 0; the flag requires --frames (parseError otherwise).
  std::optional<int> simulateCloseAt;
  /// --export-dir <dir> (E17 1C.3): after an ok --run-plate, --run-plate-loop or --run-cycle,
  /// write the result tables (CSV, through the 1C.2 builders) into this existing directory.
  /// Empty when the flag is absent. The directory is checked by the run command, not here.
  std::string exportDir;
  /// --export-time <YYYY-MM-DDTHH:MM:SSZ> (E17 1C.3): the exact 20-character UTC instant written
  /// verbatim as exported_utc, so two runs give the same bytes. Empty when absent (the run
  /// command then reads the wall clock). Requires --export-dir, or --sweep (E18 2E.7), where it
  /// is written as exported_utc and created_utc of the sweep CSV.
  std::string exportTime;
  /// E18 2E.7: --sweep FIELD,FROM,TO,N — the headless one-input sweep of an --open design.
  /// Absent when the flag is absent.
  std::optional<SweepOption> sweep;
  /// --sweep-node <node id>: the Builder node a cycle sweep field edits. Requires --sweep.
  std::string sweepNode;
  /// --dump-sweep-csv <out.csv>: where the sweep writes its SI CSV. Requires --sweep, which
  /// requires it.
  std::string dumpSweepCsv;
};

/// Parse the native shell's flags. Unknown flags and flags missing their operands remain ignored
/// for backward compatibility, except --cpu-threads, whose operand is required and must be an
/// integer in [0, 256] (parseError on failure), and --simulate-close-at, whose operand is
/// required, must be an integer >= 0 and needs --frames somewhere on the line (parseError on
/// failure). --state-dir requires a path. --export-dir and --export-time (E17 1C.3) are strict
/// too: each needs a non-empty operand, --export-time must be exactly YYYY-MM-DDTHH:MM:SSZ (no
/// calendar check), and both need one of --run-plate, --run-plate-loop or --run-cycle on the
/// line, --export-time also --export-dir (parseError otherwise). An invalid --plate-backend
/// exits 2, matching the historical command-line behavior.
///
/// E18 2E.7: --sweep, --sweep-node and --dump-sweep-csv are strict. --sweep needs an operand of
/// the shape FIELD,FROM,TO,N (a non-empty field, two finite reals, a non-negative integer),
/// --open and --dump-sweep-csv; --sweep-node and --dump-sweep-csv need --sweep. A sweep line may
/// carry the plate-source modifiers (--plate-use-sample, --import-stl, --accept-legacy-bindings,
/// --plate-backend, --cpu-threads) and --export-time; any flag that selects or extends another
/// run (--run-plate, --run-cycle, --export-dir, ...) is refused with a parseError that names it.
/// With --sweep, --export-time no longer needs --export-dir.
///
/// E19 (ruling 30): --plate-cancel-probe is strict: its operand is fraction:<f> (a finite f >= 0),
/// note:<text> (non-empty) or ms:<n> (an integer >= 0), optionally followed by ",destroy"; it
/// needs --run-plate, --run-plate-loop or --run-transient (one of the three: --run-transient
/// beside either other is refused) and refuses --plate-async, --dump-plate-json,
/// --dump-plate-loop-json, --apply-loop-to-evaporator, --export-dir and --dump-transient-json
/// (parseError).
Options parseArgs(int argc, char** argv);
#ifdef _WIN32
/// Read only --state-dir's operand from the wide argv supplied by the process entry point.
Options parseArgs(int argc, char** argv, int wideArgc, const wchar_t* const* wideArgv);
/// Tokenize the process command line before encoding arguments for the legacy narrow flags.
Options parseWindowsCommandLine(const wchar_t* commandLine);
#endif

}  // namespace cryostudio
