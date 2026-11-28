/* Symbols that GCC 14's static libstdc++ expects from a newer glibc, mapped to glibc 2.5 equivalents. */
#include <stdlib.h>
char __libc_single_threaded = 0;   /* 0 = always use atomic refcounts: always correct */
char *secure_getenv(const char *name) { return getenv(name); }
unsigned long __isoc23_strtoul(const char *s, char **end, int base) { return strtoul(s, end, base); }

/* long double maths for GCC 14's <cmath> (see maemo-cxx11-compat.h): long double == double on ARM EABI. */
#include <math.h>
static double modf_l(long double x, long double *ip) { double d; double r = modf((double)x, &d); *ip = d; return r; }
long double acosl(long double x) { return acos(x); }
long double asinl(long double x) { return asin(x); }
long double atanl(long double x) { return atan(x); }
long double ceill(long double x) { return ceil(x); }
long double cosl(long double x) { return cos(x); }
long double coshl(long double x) { return cosh(x); }
long double expl(long double x) { return exp(x); }
long double fabsl(long double x) { return fabs(x); }
long double floorl(long double x) { return floor(x); }
long double logl(long double x) { return log(x); }
long double log10l(long double x) { return log10(x); }
long double sinl(long double x) { return sin(x); }
long double sinhl(long double x) { return sinh(x); }
long double sqrtl(long double x) { return sqrt(x); }
long double tanl(long double x) { return tan(x); }
long double tanhl(long double x) { return tanh(x); }
long double acoshl(long double x) { return acosh(x); }
long double asinhl(long double x) { return asinh(x); }
long double atanhl(long double x) { return atanh(x); }
long double cbrtl(long double x) { return cbrt(x); }
long double erfl(long double x) { return erf(x); }
long double erfcl(long double x) { return erfc(x); }
long double exp2l(long double x) { return exp2(x); }
long double expm1l(long double x) { return expm1(x); }
long double lgammal(long double x) { return lgamma(x); }
long double log1pl(long double x) { return log1p(x); }
long double log2l(long double x) { return log2(x); }
long double logbl(long double x) { return logb(x); }
long double nearbyintl(long double x) { return nearbyint(x); }
long double rintl(long double x) { return rint(x); }
long double roundl(long double x) { return round(x); }
long double tgammal(long double x) { return tgamma(x); }
long double truncl(long double x) { return trunc(x); }
long double atan2l(long double x, long double y) { return atan2(x, y); }
long double fmodl(long double x, long double y) { return fmod(x, y); }
long double powl(long double x, long double y) { return pow(x, y); }
long double copysignl(long double x, long double y) { return copysign(x, y); }
long double fdiml(long double x, long double y) { return fdim(x, y); }
long double fmaxl(long double x, long double y) { return fmax(x, y); }
long double fminl(long double x, long double y) { return fmin(x, y); }
long double hypotl(long double x, long double y) { return hypot(x, y); }
long double nextafterl(long double x, long double y) { return nextafter(x, y); }
long double remainderl(long double x, long double y) { return remainder(x, y); }
long double nexttowardl(long double x, long double y) { return nextafter(x, y); }
long double frexpl(long double x, int *e) { return frexp(x, e); }
long double ldexpl(long double x, int e) { return ldexp(x, e); }
long double modfl(long double x, long double *ip) { return modf_l(x, ip); }
long double fmal(long double x, long double y, long double z) { return (x * y + z); }
int ilogbl(long double x) { return ilogb(x); }
long long llrintl(long double x) { return llrint(x); }
long long llroundl(long double x) { return llround(x); }
long lrintl(long double x) { return lrint(x); }
long lroundl(long double x) { return lround(x); }
long double nanl(const char *s) { return nan(s); }
long double remquol(long double x, long double y, int *q) { return remquo(x, y, q); }
long double scalblnl(long double x, long x2) { return scalbln(x, x2); }
long double scalbnl(long double x, int e) { return scalbn(x, e); }

/* quick_exit: no at_quick_exit handlers are ever registered by this program. */
#include <unistd.h>
int at_quick_exit(void (*fn)(void)) { (void)fn; return 0; }
void quick_exit(int status) { _exit(status); }

/* std::random_device in GCC 14's static libstdc++ (not used by OpenBLOX, but linked
 * in) wants these newer glibc functions. Failing makes it fall back to /dev/urandom. */
#include <errno.h>
#include <stdarg.h>
#include <sys/ioctl.h>
int getentropy(void *buf, size_t len) { (void)buf; (void)len; errno = ENOSYS; return -1; }
unsigned int arc4random(void) { return (unsigned int)random(); }
int __ioctl_time64(int fd, unsigned long req, ...) {
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    return ioctl(fd, req, arg);
}
