// ============================================================================================
// main.cpp - the e19_alpha command line (E19.a1 spike; never merged, see README.md).
//
// Modes are added build step by build step (alpha plan, section 7). Every mode that writes a
// compared output keeps paths, widths, times and SHAs out of it (plan section 0).
// ============================================================================================
#include <cstdio>
#include <cstring>
#include <string>

#ifndef E19A_GIT_SHA
#define E19A_GIT_SHA "unknown"
#endif

namespace {

void printUsage(std::FILE* to) {
  std::fputs(
      "e19_alpha - E19 alpha CFD spike (test-only, never merged)\n"
      "\n"
      "usage:\n"
      "  e19_alpha --version          print the git SHA the build was configured at\n"
      "  e19_alpha --help             print this text\n",
      to);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    printUsage(stderr);
    return 2;
  }
  const std::string mode = argv[1];
  if (mode == "--version") {
    std::printf("%s\n", E19A_GIT_SHA);
    return 0;
  }
  if (mode == "--help" || mode == "-h") {
    printUsage(stdout);
    return 0;
  }
  std::fprintf(stderr, "e19_alpha: unknown mode '%s'\n\n", mode.c_str());
  printUsage(stderr);
  return 2;
}
