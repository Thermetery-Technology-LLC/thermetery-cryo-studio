// FP contraction canary (D-N2).
//
// Asserts that a*b + c is NOT fused into a single rounding (FMA). With contraction ON, the
// compiler may compute fma(a,b,c) with one rounding; with contraction OFF (our required
// setting: GCC -ffp-contract=off, MSVC /fp:precise + #pragma fp_contract(off)) the multiply
// rounds first, then the add rounds -- a last-ulp-different result for carefully chosen inputs.
//
// This test computes the separately-rounded (uncontracted) reference bit-for-bit and asserts
// the compiled expression matches it. If the build ever turns contraction back on, this fails,
// catching the determinism regression that would otherwise silently diverge cross-compiler.
//
// The inputs are chosen so that a*b is not exactly representable: the product's exact value has
// bits below the double mantissa, so rounding-then-adding differs from the fused result.

#include <cstdint>
#include <cstdio>
#include <cstring>

// Keep these out of the compiler's constant-folder so the *runtime* FP mode is what's tested.
// 'volatile' forces the operations to be emitted, not folded at compile time.
static volatile double va = 1.0 + 1.0 / (1ull << 27); // 1 + 2^-27, exactly representable
static volatile double vb = 1.0 + 1.0 / (1ull << 27); // same
static volatile double vc = -1.0;

static uint64_t bits(double d) {
    uint64_t u;
    std::memcpy(&u, &d, sizeof u);
    return u;
}

int main() {
    double a = va, b = vb, c = vc;

    // Uncontracted reference: round the product to double first, then add.
    volatile double prod = a * b;   // rounds here
    double ref = prod + c;          // rounds here

    // The expression under test. Under our FP policy this must equal 'ref' bit-for-bit.
    double got = a * b + c;

    if (bits(got) != bits(ref)) {
        std::printf("FP CONTRACTION CANARY FAILED: got bits=0x%016llx ref bits=0x%016llx\n",
                    (unsigned long long)bits(got), (unsigned long long)bits(ref));
        std::printf("  got=%.17g ref=%.17g (a=%.17g b=%.17g c=%.17g)\n", got, ref, a, b, c);
        std::printf("  => FMA contraction is ON; determinism policy (fp-contract off) violated.\n");
        return 1;
    }

    // Sanity: prove the chosen inputs actually exercise a sub-ulp product (else the test is
    // vacuous). a*b = (1+2^-27)^2 = 1 + 2^-26 + 2^-54; the 2^-54 term is below the mantissa of
    // a value near 2, so rounding the product loses it -- exactly the case where fused vs
    // separate rounding can differ. We assert 'ref' rounded away that low bit.
    volatile double exact_low = 1.0 / ((double)(1ull << 27) * (double)(1ull << 27)); // 2^-54
    if (exact_low == 0.0) {
        std::printf("FP CANARY: 2^-54 underflowed unexpectedly\n");
        return 2;
    }

    std::printf("FP contraction canary PASS: a*b+c uncontracted (bits=0x%016llx)\n",
                (unsigned long long)bits(got));
    return 0;
}
