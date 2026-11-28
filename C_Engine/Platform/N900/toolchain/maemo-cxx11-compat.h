/* Declarations GCC 14's C++11 headers expect from the C library, missing from
 * glibc 2.5's headers (Maemo 5). Force-included with -include; must not include
 * anything itself. Definitions are in glibc-compat.c. On ARM EABI long double is
 * the same as double, so the long double maths functions wrap the double ones.
 *
 * glibc 2.5 also declares int isnan(double) / isinf(double), which clash with
 * libstdc++'s constexpr versions: they are renamed here; <cmath> #undefs the
 * macros again before declaring std::isnan / std::isinf. */
#ifndef MAEMO_CXX11_COMPAT_H
#define MAEMO_CXX11_COMPAT_H
#ifdef __cplusplus
#define isnan __maemo_glibc_isnan
#define isinf __maemo_glibc_isinf
extern "C" {
int at_quick_exit(void (*fn)(void)) throw();
void quick_exit(int status) throw() __attribute__((noreturn));
long double acosl(long double x) throw();
long double asinl(long double x) throw();
long double atanl(long double x) throw();
long double ceill(long double x) throw();
long double cosl(long double x) throw();
long double coshl(long double x) throw();
long double expl(long double x) throw();
long double fabsl(long double x) throw();
long double floorl(long double x) throw();
long double logl(long double x) throw();
long double log10l(long double x) throw();
long double sinl(long double x) throw();
long double sinhl(long double x) throw();
long double sqrtl(long double x) throw();
long double tanl(long double x) throw();
long double tanhl(long double x) throw();
long double acoshl(long double x) throw();
long double asinhl(long double x) throw();
long double atanhl(long double x) throw();
long double cbrtl(long double x) throw();
long double erfl(long double x) throw();
long double erfcl(long double x) throw();
long double exp2l(long double x) throw();
long double expm1l(long double x) throw();
long double lgammal(long double x) throw();
long double log1pl(long double x) throw();
long double log2l(long double x) throw();
long double logbl(long double x) throw();
long double nearbyintl(long double x) throw();
long double rintl(long double x) throw();
long double roundl(long double x) throw();
long double tgammal(long double x) throw();
long double truncl(long double x) throw();
long double atan2l(long double x, long double y) throw();
long double fmodl(long double x, long double y) throw();
long double powl(long double x, long double y) throw();
long double copysignl(long double x, long double y) throw();
long double fdiml(long double x, long double y) throw();
long double fmaxl(long double x, long double y) throw();
long double fminl(long double x, long double y) throw();
long double hypotl(long double x, long double y) throw();
long double nextafterl(long double x, long double y) throw();
long double remainderl(long double x, long double y) throw();
long double nexttowardl(long double x, long double y) throw();
long double frexpl(long double x, int *e) throw();
long double ldexpl(long double x, int e) throw();
long double modfl(long double x, long double *ip) throw();
long double fmal(long double x, long double y, long double z) throw();
int ilogbl(long double x) throw();
long long llrintl(long double x) throw();
long long llroundl(long double x) throw();
long lrintl(long double x) throw();
long lroundl(long double x) throw();
long double nanl(const char *s) throw();
long double remquol(long double x, long double y, int *q) throw();
long double scalblnl(long double x, long x2) throw();
long double scalbnl(long double x, int e) throw();
}
#endif
#endif
