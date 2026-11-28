/* Threshold/Pfa conversion for the settings dialog and parameter snapshots. */
#include "radar_rx.h"

#include <math.h>

/* Continued fraction of the incomplete beta function (modified Lentz). */
static double beta_cf(double a, double b, double x)
{
    const double tiny = 1e-300;
    double c = 1.0, d = 1.0 - (a + b) * x / (a + 1.0);
    if (fabs(d) < tiny) d = tiny;
    d = 1.0 / d;
    double h = d;
    for (int m = 1; m <= 1000; m++) {
        const int m2 = 2 * m;
        double aa = m * (b - m) * x / ((a + m2 - 1.0) * (a + m2));
        d = 1.0 + aa * d;  if (fabs(d) < tiny) d = tiny;
        c = 1.0 + aa / c;  if (fabs(c) < tiny) c = tiny;
        d = 1.0 / d;
        h *= d * c;
        aa = -(a + m) * (a + b + m) * x / ((a + m2) * (a + m2 + 1.0));
        d = 1.0 + aa * d;  if (fabs(d) < tiny) d = tiny;
        c = 1.0 + aa / c;  if (fabs(c) < tiny) c = tiny;
        d = 1.0 / d;
        const double del = d * c;
        h *= del;
        if (fabs(del - 1.0) < 1e-15) break;
    }
    return h;
}

/* Regularized incomplete beta function I_x(a, b) (MATLAB's betainc). */
static double beta_inc(double x, double a, double b)
{
    if (x <= 0.0) return 0.0;
    if (x >= 1.0) return 1.0;
    const double lfront = lgamma(a + b) - lgamma(a) - lgamma(b) + a * log(x) + b * log1p(-x);
    if (x < (a + 1.0) / (a + b + 2.0))
        return exp(lfront) * beta_cf(a, b, x) / a;
    return 1.0 - exp(lfront) * beta_cf(b, a, 1.0 - x) / b;
}

/* Regularized lower incomplete gamma function P(a, x) (MATLAB's gammainc(x, a)). */
static double gamma_p(double a, double x)
{
    if (!(x > 0.0)) return 0.0;
    const double lfront = -x + a * log(x) - lgamma(a);
    if (x < a + 1.0) {                                        /* series */
        double ap = a, del = 1.0 / a, sum = del;
        for (int n = 0; n < 100000; n++) {
            ap += 1.0;
            del *= x / ap;
            sum += del;
            if (fabs(del) < fabs(sum) * 1e-16) break;
        }
        return sum * exp(lfront);
    }
    const double tiny = 1e-300;                               /* continued fraction of Q(a, x) */
    double bb = x + 1.0 - a, c = 1.0 / tiny, d = 1.0 / bb, h = d;
    for (int i = 1; i < 100000; i++) {
        const double an = -i * (i - a);
        bb += 2.0;
        d = an * d + bb;  if (fabs(d) < tiny) d = tiny;
        c = bb + an / c;  if (fabs(c) < tiny) c = tiny;
        d = 1.0 / d;
        const double del = d * c;
        h *= del;
        if (fabs(del - 1.0) < 1e-16) break;
    }
    return 1.0 - exp(lfront) * h;
}

/* Distribution function of the statistic for unit noise (cfar_statistic.m). */
static double statistic_cdf(const RadarConfig *cfg, double z, double L)
{
    if (z < 0.0) z = 0.0;
    switch (cfg->cfarType) {
    case CFAR_GO: { const double n = cfg->cfarNHalf * L, F = gamma_p(n, n * z); return F * F; }
    case CFAR_SO: { const double n = cfg->cfarNHalf * L, F = gamma_p(n, n * z); return F * (2.0 - F); }
    case CFAR_OS: {
        const int N = cfg->nTrain, k = cfg->cfarOsK;
        return beta_inc(gamma_p(L, L * z), k, N - k + 1);
    }
    case CFAR_CE: {                       /* the table of cfar_ce_table.m: log G linear in log z */
        const int n = cfg->nCeTable;
        const double *x = cfg->ceLogZ, *y = cfg->ceLogG;
        if (!(z > 0.0)) return 0.0;
        const double lz = log(z);
        double lg;
        if (lz <= x[0]) lg = y[0] + (y[1] - y[0]) / (x[1] - x[0]) * (lz - x[0]);
        else if (lz >= x[n - 1]) lg = 0.0;
        else {
            int lo = 0, hi = n - 1;                        /* x[lo] <= lz < x[hi] */
            while (hi - lo > 1) { const int mid = (lo + hi) / 2; if (x[mid] <= lz) lo = mid; else hi = mid; }
            lg = y[lo] + (y[hi] - y[lo]) * (lz - x[lo]) / (x[hi] - x[lo]);
        }
        return exp(lg < 0.0 ? lg : 0.0);
    }
    default: { const double n = cfg->nTrain * L; return gamma_p(n, n * z); }
    }
}

double cfar_pfa(const RadarConfig *cfg, double alpha)
{
    const double L = cfg->nLooks;
    if (!(L > 0.0) || cfg->nTrain < 1 || !(alpha >= 0.0)) return NAN;
    if (cfg->cfarType == CFAR_CE && cfg->nCeTable < 2) return NAN;   /* (no table in the file) */
    if (cfg->cfarType == CFAR_CA) return beta_inc(1.0 / (1.0 + alpha / cfg->nTrain), cfg->nTrain * L, L);
    /* P(Z < S/alpha) over the density of S: 8-point Gauss-Legendre on 2000
     * panels of [0, sHi] (cfar_quadrature.m) */
    static const double x[8] = { -0.9602898564975363, -0.7966664774136267, -0.5255324099163290, -0.1834346424956498,
                                  0.1834346424956498,  0.5255324099163290,  0.7966664774136267,  0.9602898564975363 };
    static const double g[8] = { 0.1012285362903763, 0.2223810344533745, 0.3137066458778873, 0.3626837833783620,
                                 0.3626837833783620, 0.3137066458778873, 0.2223810344533745, 0.1012285362903763 };
    const int nP = 2000;
    const double sHi = (L + 10.0 * sqrt(L) + 75.0) / L, h = sHi / nP, lc = L * log(L) - lgamma(L);
    double sum = 0.0;
    for (int p = 0; p < nP; p++) {
        const double mid = (p + 0.5) * h;
        for (int i = 0; i < 8; i++) {
            const double s = mid + x[i] * h / 2.0;
            sum += g[i] * h / 2.0 * statistic_cdf(cfg, s / alpha, L) * exp(lc + (L - 1.0) * log(s) - L * s);
        }
    }
    return sum;
}

const char *cfar_type_name(int type)
{
    return type == CFAR_GO ? "GO" : type == CFAR_SO ? "SO" : type == CFAR_OS ? "OS" : type == CFAR_CE ? "CE" : "CA";
}
