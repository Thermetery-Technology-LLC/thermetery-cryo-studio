// ============================================================================================
// checks.hpp - the analytic checks V1 to V12 of the alpha plan (section 5).
//
// Each check prints PASS / FAIL lines (no path, width, time or SHA in them) and the runner
// exits non-zero on any failure. With --out DIR the lines are also written to DIR/check.txt.
// ============================================================================================
#pragma once

#include <string>
#include <vector>

namespace e19a {

struct CheckOptions {
  std::string outDir;  ///< empty: print only
  int threads = 0;     ///< solver pool request for checks that solve (0 = the width rule)
};

/// Run the named checks in the order given ("smoke" and "all" expand to their lists). Returns
/// the process exit code: 0 all passed, 1 a check failed, 2 a usage error.
int runChecks(const std::vector<std::string>& names, const CheckOptions& opt);

}  // namespace e19a
