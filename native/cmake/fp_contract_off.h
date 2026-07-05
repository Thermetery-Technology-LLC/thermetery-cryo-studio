// Forced-include header (MSVC /FI) that disables floating-point contraction in every
// translation unit, matching GCC's -ffp-contract=off. Ensures a*b+c is never fused into
// a single FMA, which would change the last-ulp result and break cross-compiler
// determinism gates (D-N2). GCC gets the equivalent via the -ffp-contract=off flag.
#pragma once
#if defined(_MSC_VER)
#pragma fp_contract(off)
#endif
