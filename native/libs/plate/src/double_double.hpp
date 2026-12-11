#pragma once
// Portable double-double ("double-word") arithmetic for the Adaptive geometry
// predicates (E17 P2, D-E17-12).
//
// Why: the Adaptive CAD adapter (adaptive_geometry.cpp, the curved-channel
// sections in adaptive_channels.cpp) was written in long double. That type is
// 64-bit-significand x87 on the Windows toolchain (w64devkit/mingw-w64 GCC),
// IEEE binary128 on Linux aarch64, and plain double under MSVC, so the same CAD
// was accepted on one platform and refused on another (see
// docs/design/e17-long-double-audit.md). A value of this type is the unevaluated
// sum hi+lo of two IEEE doubles with |lo| <= ulp(hi)/2. Every operation below is
// a fixed sequence of IEEE double additions, subtractions, multiplications,
// divisions and square roots, so a result is bit-identical on every platform
// that has IEEE double with round-to-nearest and no FP contraction (the repo
// builds with -ffp-contract=off, and MSVC force-includes cmake/fp_contract_off.h).
//
// Accuracy: with u = 2^-53, addition and multiplication are AccurateDWPlusDW
// (relative error below 3u^2) and DWTimesDW1 without FMA (below 7u^2) from
// Joldes, Muller and Popescu, "Tight and rigorous error bounds for basic
// building blocks of double-word arithmetic", ACM TOMS 44(2), 2017. Division is
// a three-quotient long division and sqrt one Karp-Markstein step; neither has
// a proof here. relativeError = 16u^2 = 2^-102 is the bound the callers use; a
// 400-bit reference measured at most 1.3u^2 (+), 1.8u^2 (*), 1.6u^2 (/) and
// 2.4u^2 (sqrt) over 2e6 operand pairs (docs/design/e17-long-double-audit.md).
// plate::adaptive_geometry checks exact products, two error identities, zero
// signs and infinity. The difference and the product of two doubles (so of
// float CAD and double box coordinates) are exact.
//
// Not supported, by design: overflow/underflow handling beyond IEEE double
// (operands stay far inside 2^-900..2^900 for geometry in metres), NaN payloads.
// A non-finite hi is propagated with lo=0 so infinity sentinels compare
// correctly.
#include <cmath>
#include <stdexcept>

namespace cryo::plate::detail {

class DoubleDouble {
 public:
  // Bound on the relative error of one +, -, *, / or sqrt (see above).
  static constexpr double relativeError = 0x1p-102;

  double hi{0}, lo{0};

  constexpr DoubleDouble() = default;
  // Implicit from double (and so from float and int): exact.
  constexpr DoubleDouble(double value) : hi(value), lo(0) {}
  static constexpr DoubleDouble raw(double high, double low) {DoubleDouble d;d.hi=high;d.lo=low;return d;}
  static DoubleDouble infinity() {return DoubleDouble(HUGE_VAL);}

  // Correctly rounded: hi is round-to-nearest of hi+lo because |lo|<=ulp(hi)/2.
  explicit operator double() const {return hi;}
  explicit operator float() const {return static_cast<float>(hi);}

  // Error-free transformations (Knuth TwoSum, Dekker Fast2Sum, Dekker split
  // and TwoProduct without FMA).
  static void twoSum(double a,double b,double& s,double& e) {
    s=a+b;const double bb=s-a;e=(a-(s-bb))+(b-bb);
  }
  static void fastTwoSum(double a,double b,double& s,double& e) {s=a+b;e=b-(s-a);}
  static void split(double a,double& high,double& low) {
    const double t=134217729.0*a; // 2^27+1
    high=t-(t-a);low=a-high;
  }
  static void twoProduct(double a,double b,double& p,double& e) {
    p=a*b;double ah,al,bh,bl;split(a,ah,al);split(b,bh,bl);
    e=((ah*bh-p)+ah*bl+al*bh)+al*bl;
  }

  friend DoubleDouble operator-(const DoubleDouble& a) {return raw(-a.hi,-a.lo);}
  friend DoubleDouble operator+(const DoubleDouble& a,const DoubleDouble& b) {
    double s,e,t,f;twoSum(a.hi,b.hi,s,e);
    if(!std::isfinite(s))return DoubleDouble(s);
    twoSum(a.lo,b.lo,t,f);e+=t;fastTwoSum(s,e,s,e);e+=f;fastTwoSum(s,e,s,e);
    // An exact zero sum takes IEEE's sign: -0 only for (-0)+(-0).
    if(s==0)return DoubleDouble(a.hi+b.hi==0?a.hi+b.hi:0.0);
    return raw(s,e);
  }
  friend DoubleDouble operator-(const DoubleDouble& a,const DoubleDouble& b) {return a+(-b);}
  friend DoubleDouble operator*(const DoubleDouble& a,const DoubleDouble& b) {
    double p,e;twoProduct(a.hi,b.hi,p,e);
    if(!std::isfinite(p) || p==0)return DoubleDouble(p); // a zero factor: IEEE's signed zero
    e+=a.hi*b.lo+a.lo*b.hi;fastTwoSum(p,e,p,e);return raw(p,e);
  }
  friend DoubleDouble operator/(const DoubleDouble& a,const DoubleDouble& b) {
    const double q1=a.hi/b.hi;
    if(!std::isfinite(q1) || !std::isfinite(b.hi) || q1==0)return DoubleDouble(q1);
    DoubleDouble r=a-b*q1;const double q2=r.hi/b.hi;
    r=r-b*q2;const double q3=r.hi/b.hi;
    double s,e;fastTwoSum(q1,q2,s,e);return raw(s,e)+q3;
  }
  DoubleDouble& operator+=(const DoubleDouble& b) {return *this=*this+b;}
  DoubleDouble& operator-=(const DoubleDouble& b) {return *this=*this-b;}
  DoubleDouble& operator*=(const DoubleDouble& b) {return *this=*this*b;}
  DoubleDouble& operator/=(const DoubleDouble& b) {return *this=*this/b;}

  // Normalized representations are unique, so these compare exact values.
  friend bool operator==(const DoubleDouble& a,const DoubleDouble& b) {return a.hi==b.hi && a.lo==b.lo;}
  friend bool operator!=(const DoubleDouble& a,const DoubleDouble& b) {return !(a==b);}
  friend bool operator<(const DoubleDouble& a,const DoubleDouble& b) {return a.hi<b.hi || (a.hi==b.hi && a.lo<b.lo);}
  friend bool operator>(const DoubleDouble& a,const DoubleDouble& b) {return b<a;}
  friend bool operator<=(const DoubleDouble& a,const DoubleDouble& b) {return !(b<a);}
  friend bool operator>=(const DoubleDouble& a,const DoubleDouble& b) {return !(a<b);}
};

inline DoubleDouble abs(const DoubleDouble& a) {return a.hi<0?-a:DoubleDouble::raw(std::abs(a.hi),a.lo);}
inline bool isfinite(const DoubleDouble& a) {return std::isfinite(a.hi);}
inline DoubleDouble floor(const DoubleDouble& a) {
  const double high=std::floor(a.hi);
  if(high!=a.hi)return DoubleDouble(high);
  if(high==0)return a; // a normalized zero has lo==0; keep its sign
  double s,e;DoubleDouble::fastTwoSum(high,std::floor(a.lo),s,e);return DoubleDouble::raw(s,e);
}
inline DoubleDouble ldexp(const DoubleDouble& a,int exponent) {
  return DoubleDouble::raw(std::ldexp(a.hi,exponent),std::ldexp(a.lo,exponent));
}
// One Newton step from the double square root (Karp and Markstein).
inline DoubleDouble sqrt(const DoubleDouble& a) {
  if(!(a.hi>0))return DoubleDouble(std::sqrt(a.hi));
  const double root=std::sqrt(a.hi);
  const DoubleDouble residual=a-DoubleDouble(root)*root;
  return DoubleDouble(root)+residual.hi/(2*root);
}

// Exact arithmetic for the few geometric decisions that must not depend on
// rounding at all (the shared-vertex and shared-edge excuses in
// adaptive_geometry.cpp). A value is a nonoverlapping expansion: an unevaluated
// sum of doubles in increasing magnitude, none zero (Shewchuk, "Adaptive
// precision floating-point arithmetic and fast robust geometric predicates",
// Discrete Comput. Geom. 18, 1997: Grow-Expansion and Scale-Expansion with zero
// elimination, Theorems 10 and 19). Every TwoSum and TwoProduct above is
// error-free, so sums, differences and products are EXACT, and the sign of
// the value is the sign of its largest component. Nothing is measured or
// bounded here: the result is the exact sign, the same on every platform.
// Valid while no product underflows or overflows: coordinates in metres stay
// far inside both limits (a product of four float differences needs about
// 2^-900 or 2^+900 to fail).
class Expansion {
 public:
  // Largest expansion the callers build: a 3x3 determinant of differences,
  // each difference two terms, is at most 3*2*2*(2*2*2*2) = 192 terms.
  static constexpr int capacity = 192;

  Expansion() = default;
  explicit Expansion(double value) {if(value!=0)c_[n_++]=value;}
  // a - b exactly, as at most two terms.
  static Expansion difference(double a,double b) {
    double s,e;DoubleDouble::twoSum(a,-b,s,e);Expansion x;
    if(e!=0)x.c_[x.n_++]=e;
    if(s!=0)x.c_[x.n_++]=s;
    return x;
  }
  int sign() const {return n_==0?0:(c_[n_-1]>0?1:-1);}
  int size() const {return n_;}

  friend Expansion operator-(const Expansion& a) {Expansion r;r.n_=a.n_;for(int i=0;i<a.n_;++i)r.c_[i]=-a.c_[i];return r;}
  friend Expansion operator+(const Expansion& a,const Expansion& b) {
    const Expansion& large=a.n_>=b.n_?a:b;const Expansion& small=a.n_>=b.n_?b:a;
    Expansion r;r.n_=large.n_;for(int i=0;i<large.n_;++i)r.c_[i]=large.c_[i];
    for(int j=0;j<small.n_;++j)r.grow(small.c_[j]);
    return r;
  }
  friend Expansion operator-(const Expansion& a,const Expansion& b) {return a+(-b);}
  friend Expansion operator*(const Expansion& a,const Expansion& b) {
    const Expansion& large=a.n_>=b.n_?a:b;const Expansion& small=a.n_>=b.n_?b:a;
    Expansion r;for(int j=0;j<small.n_;++j)r=r+large.scaled(small.c_[j]);
    return r;
  }

 private:
  double c_[capacity];
  int n_{0};

  void push(double value) {
    // The capacity bounds every caller's expression by construction; reaching
    // it is a programming error, reported as an allocation failure.
    if(n_==capacity)throw std::length_error("exact expansion capacity");
    c_[n_++]=value;
  }
  // Grow-Expansion with zero elimination: this += b, in place.
  void grow(double b) {
    double q=b;int kept=0;
    for(int i=0;i<n_;++i){double s,e;DoubleDouble::twoSum(q,c_[i],s,e);if(e!=0)c_[kept++]=e;q=s;}
    n_=kept;if(q!=0)push(q);
  }
  // Scale-Expansion with zero elimination: this * b.
  Expansion scaled(double b) const {
    Expansion r;if(n_==0 || b==0)return r;
    double q,low;DoubleDouble::twoProduct(c_[0],b,q,low);if(low!=0)r.push(low);
    for(int i=1;i<n_;++i) {
      double high,product,sum,e;DoubleDouble::twoProduct(c_[i],b,high,product);
      DoubleDouble::twoSum(q,product,sum,e);if(e!=0)r.push(e);
      DoubleDouble::fastTwoSum(high,sum,q,e);if(e!=0)r.push(e);
    }
    if(q!=0)r.push(q);
    return r;
  }
};

}  // namespace cryo::plate::detail
