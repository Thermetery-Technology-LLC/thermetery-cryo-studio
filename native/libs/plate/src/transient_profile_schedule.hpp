// Internal transient profile binding and schedule construction.  Kept separate from the
// stateful march so the public transient surface remains a composition root.
#pragma once

#include <string>
#include <vector>

#include "cryo/plate/transient.hpp"

namespace cryo::plate::transient_detail {

/// Per-source profile binding.  The pointers borrow TransientInput::profiles.
struct ProfileBindings {
  std::vector<const PowerProfile*> bySource;
  std::vector<cryo::SimWarning> warnings;
};

ProfileBindings resolveProfileBindings(const TransientInput& input);
bool profileValid(const PowerProfile& p, std::string& why);

}  // namespace cryo::plate::transient_detail
