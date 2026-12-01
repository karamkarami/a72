/* Receiver capture, retained extractor and configuration tests. */
#include "radar_rx.h"
#include "extractor.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                                              printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ------------------------------------------------------------------------ */

typedef struct { Detection plots[16]; int n; } PlotList;

static void collect_plot(void *user, const Detection *plot)
{
    PlotList *l = user;
    if (l->n < 16) l->plots[l->n++] = *plot;
}

static Detection det_at(int b, int r, int d, double power, double az)
{
    Detection x;
    memset(&x, 0, sizeof x);
    x.beam = b; x.rIdx = r; x.dIdx = d; x.power = power; x.az_deg = az; x.range_m = 1000.0 * r;
    return x;
}

static void test_extractor(void)
{
    Extractor e;
    PlotList l = { .n = 0 };
    extractor_init(&e, 32, 3, 1);
    /* target A: 5 updates, peak in the third, moves one range cell and wraps in Doppler */
    for (int k = 0; k < 5; k++) {
        Detection d[2];
        int n = 0;
        d[n++] = det_at(4, 100 + (k == 3), k < 3 ? 31 : 0, k == 2 ? 50.0 : 10.0, 10.0 + k);
        if (k == 1) d[n++] = det_at(10, 300, 5, 99.0, 11.0);    /* single hit: no plot */
        extractor_update(&e, d, n, 0, collect_plot, &l);
    }
    CHECK(l.n == 0, "no plot may close while the target is still detected (%d)", l.n);
    extractor_update(&e, NULL, 0, 0, collect_plot, &l);      /* first miss: still open */
    CHECK(l.n == 0, "plot closed after the first miss (maxMiss = 1)");
    extractor_update(&e, NULL, 0, 0, collect_plot, &l);      /* second miss: closes */
    CHECK(l.n == 1, "expected 1 plot, got %d", l.n);
    if (l.n == 1) {
        CHECK(l.plots[0].hits == 5, "hits %d", l.plots[0].hits);
        CHECK(fabs(l.plots[0].az_deg - 12.0) < 1e-9, "plot azimuth %g (strongest detection)", l.plots[0].az_deg);
    }
    /* flush closes an open group with enough hits */
    l.n = 0;
    for (int k = 0; k < 3; k++) {
        Detection d = det_at(0, 50, 7, 5.0, 100.0 + k);
        extractor_update(&e, &d, 1, 0, collect_plot, &l);
    }
    extractor_update(&e, NULL, 0, 1, collect_plot, &l);
    CHECK(l.n == 1, "flush: expected 1 plot, got %d", l.n);
    extractor_free(&e);
}

/* The extractor (hash grid) against the linear search of plot_extractor.m on
 * random dense detection streams: thousands of open groups, detections that
 * fit several groups (the first, i.e. oldest, one must get them), Doppler
 * wrap-around, skipped-update weights and flushes: the same plots in the
 * same order. */
typedef struct { int beam, rIdx, dIdx, hits, miss; Detection best; } RefGroup;
typedef struct { Detection *p; int n, cap; } PlotVec;

static void vec_plot(void *user, const Detection *plot)
{
    PlotVec *v = user;
    if (v->n == v->cap) {
        v->cap = v->cap ? 2 * v->cap : 256;
        v->p = realloc(v->p, sizeof(Detection) * v->cap);
        if (!v->p) abort();
    }
    v->p[v->n++] = *plot;
}

static void ref_update(RefGroup **gp, int *ng, int *cap, int nDop, int minHits, int maxMiss, int weight,
                       const Detection *dets, int n, int flush, PlotVec *out)
{
    RefGroup *g = *gp;
    const int nOld = *ng;
    char *updated = calloc((size_t)nOld + n + 1, 1);
    for (int i = 0; i < n; i++) {
        const Detection *d = &dets[i];
        int j = -1;
        for (int k = 0; k < *ng && j < 0; k++) {
            int dDop = abs(g[k].dIdx - d->dIdx);
            if (nDop - dDop < dDop) dDop = nDop - dDop;
            if (abs(g[k].beam - d->beam) <= 1 && abs(g[k].rIdx - d->rIdx) <= 2 && dDop <= 1) j = k;
        }
        if (j < 0) {
            if (*ng == *cap) { *cap = *cap ? 2 * *cap : 64; g = realloc(g, sizeof(RefGroup) * *cap); }
            j = (*ng)++;
            g[j].hits = weight;  g[j].best = *d;
        } else {
            g[j].hits += weight;
            if (d->power > g[j].best.power) g[j].best = *d;
        }
        g[j].beam = d->beam;  g[j].rIdx = d->rIdx;  g[j].dIdx = d->dIdx;  g[j].miss = 0;
        updated[j] = 1;
    }
    int kept = 0;
    for (int k = 0; k < *ng; k++) {
        if (!updated[k]) g[k].miss++;
        if (g[k].miss > maxMiss || flush) {
            if (g[k].hits >= minHits) { Detection p = g[k].best; p.hits = g[k].hits; vec_plot(out, &p); }
        } else {
            g[kept++] = g[k];
        }
    }
    *ng = kept;
    *gp = g;
    free(updated);
}

static void test_extractor_random(void)
{
    const int nDop = 32, minHits = 3, maxMiss = 2;
    Extractor e;
    extractor_init(&e, nDop, minHits, maxMiss);
    RefGroup *g = NULL;
    int ng = 0, cap = 0, maxOpen = 0;
    PlotVec a = { NULL, 0, 0 }, b = { NULL, 0, 0 };
    Detection *dets = malloc(sizeof(Detection) * 400);
    char *used = calloc(6 * 60 * 32, 1);
    srand(99);
    for (int u = 0; u < 600; u++) {
        const int n = u % 97 == 50 ? 0 : rand() % 400;          /* dense: many groups per cell neighbourhood */
        int m = 0;
        memset(used, 0, 6 * 60 * 32);
        for (int i = 0; i < n; i++) {
            const int beam = rand() % 6, r = rand() % 60, d = rand() % nDop;
            if (used[(beam * 60 + r) * 32 + d]) continue;       /* one detection per cell */
            used[(beam * 60 + r) * 32 + d] = 1;
            dets[m] = det_at(beam, r, d, rand() / (double)RAND_MAX, 0.1 * u);
            dets[m].pulseNumber = (uint32_t)u;
            m++;
        }
        const int weight = u % 13 == 7 ? 3 : 1, flush = u % 150 == 149;
        e.weight = weight;
        extractor_update(&e, dets, m, flush, vec_plot, &a);
        ref_update(&g, &ng, &cap, nDop, minHits, maxMiss, weight, dets, m, flush, &b);
        if (e.n > maxOpen) maxOpen = e.n;
        CHECK(e.n == ng, "update %d: %d open groups, the reference has %d", u, e.n, ng);
    }
    int same = a.n == b.n;
    for (int i = 0; same && i < a.n; i++)
        same = a.p[i].beam == b.p[i].beam && a.p[i].rIdx == b.p[i].rIdx && a.p[i].dIdx == b.p[i].dIdx &&
               a.p[i].hits == b.p[i].hits && a.p[i].power == b.p[i].power && a.p[i].pulseNumber == b.p[i].pulseNumber;
    CHECK(same, "extractor: %d plots, the linear search gives %d (or they differ)", a.n, b.n);
    printf("extractor: %d plots from random streams (up to %d open groups), as the linear search\n", a.n, maxOpen);
    extractor_free(&e);
    free(g); free(a.p); free(b.p); free(dets); free(used);
}

/* ------------------------------------------------------------------------ */

/* False alarm probability of the CFAR threshold (the inverse of cfar_alpha.m):
 * CA, GO, SO and OS against their single-look closed forms (as test_cfar.m),
 * and the threshold of the configuration. */
static int load_test_config(const char *path, RadarConfig *cfg, char *err, size_t errLen)
{
    if (strcmp(path, "--embedded") == 0) return radar_config_load_default(cfg, err, errLen);
    return radar_config_load(path, cfg, err, errLen);
}

static void test_cfar_pfa(const char *configPath)
{
    RadarConfig c;
    memset(&c, 0, sizeof c);
    c.nLooks = 1.0;
    /* CA, one look: closed form (1 + alpha/N)^-N */
    for (int n = 8; n <= 300; n *= 3) {
        const double alpha = n * (pow(1e-6, -1.0 / n) - 1.0);
        c.nTrain = n;
        const double pfa = cfar_pfa(&c, alpha);
        CHECK(fabs(pfa / 1e-6 - 1.0) < 1e-9, "cfar_pfa one look, N = %d: %.6e (expected 1e-6)", n, pfa);
    }
    c.nTrain = 100;  c.nLooks = 1.5;
    CHECK(fabs(cfar_pfa(&c, 0.0) - 1.0) < 1e-12, "cfar_pfa(alpha = 0) = 1");
    c.nLooks = 0.0;
    CHECK(isnan(cfar_pfa(&c, 10.0)), "cfar_pfa without nLooks is NaN");
    /* GO, SO (Gandhi and Kassam) and OS (Rohling), one look, N = 32, halves of 16, k = 24, alpha = 10 */
    {
        const int N = 32, n = 16, k = 24;
        const double T = 10.0;
        double s = 0.0, os = 1.0, binom = 1.0;           /* binom = C(n+j-1, j) */
        for (int j = 0; j < n; j++) {
            if (j > 0) binom *= (double)(n + j - 1) / j;
            s += binom * pow(2.0 + T / n, -(n + j));
        }
        for (int i = 0; i < k; i++) os *= (double)(N - i) / (N - i + T);
        const double ref[3] = { 2.0 * pow(1.0 + T / n, -n) - 2.0 * s, 2.0 * s, os };
        const int types[3] = { CFAR_GO, CFAR_SO, CFAR_OS };
        c.nTrain = N;  c.cfarNHalf = n;  c.cfarOsK = k;  c.nLooks = 1.0;
        for (int t = 0; t < 3; t++) {
            c.cfarType = types[t];
            const double pfa = cfar_pfa(&c, T);
            printf("CFAR %s, one look, alpha 10: Pfa %.6e (closed form %.6e)\n", cfar_type_name(types[t]), pfa, ref[t]);
            CHECK(fabs(pfa / ref[t] - 1.0) < 1e-6, "cfar_pfa %s: %.6e (closed form %.6e)", cfar_type_name(types[t]), pfa,
                  ref[t]);
        }
    }
    /* the configuration: alpha was designed for cfg.cfar.pfa = 1e-8 with nLooks looks */
    RadarConfig cfg;
    char err[256];
    if (load_test_config(configPath, &cfg, err, sizeof err) != 0) return;
    if (cfg.nLooks > 0) {
        const double pfa = cfar_pfa(&cfg, cfg.alpha);
        printf("CFAR %s: alpha %.3f (%.2f dB), %d training cells, %.2f looks -> Pfa %.3e\n", cfar_type_name(cfg.cfarType),
               cfg.alpha, 10 * log10(cfg.alpha), cfg.nTrain, cfg.nLooks, pfa);
        CHECK(fabs(pfa / 1e-8 - 1.0) < 1e-3, "Pfa of the configured threshold %.4e (expected 1e-8)", pfa);
        CHECK(cfar_pfa(&cfg, cfg.alpha * 2.0) < pfa, "a higher threshold has a lower Pfa");
        if (cfg.alphaMin > 0.0) {                      /* lowest threshold: cfg.cfar.maxPfa = 1e-4 */
            const double pmax = cfar_pfa(&cfg, cfg.alphaMin);
            CHECK(fabs(pmax / 1e-4 - 1.0) < 1e-3 && cfg.alphaMin < cfg.alpha,
                  "Pfa of the lowest threshold %.4e (expected 1e-4)", pmax);
        }
    } else {
        printf("configuration without nLooks: Pfa check skipped\n");
    }
    radar_config_free(&cfg);
}

typedef struct {
    int emptyUpdates[N_PULSES];
    int plots, tracks, blockOutputs, profiles, rdMaps, antennaUpdates;
    double az, time;
    uint32_t scan;
} CaptureSink;

static void on_detections(void *user, int pulse, const Detection *reports, int n)
{
    CaptureSink *sink = user;
    CHECK(!reports && n == 0, "received detections in capture mode");
    if (pulse == PULSE_SHORT || pulse == PULSE_LONG) sink->emptyUpdates[pulse]++;
    else CHECK(0, "unexpected pulse %d", pulse);
}

static void on_plot(void *user, const Detection *plot)
{
    (void)plot;
    ((CaptureSink *)user)->plots++;
}

static void on_track(void *user, const Track *track)
{
    (void)track;
    ((CaptureSink *)user)->tracks++;
}

static void on_block(void *user, const BlockOutput *output)
{
    (void)output;
    ((CaptureSink *)user)->blockOutputs++;
}

static void on_profile(void *user, int kind, const float *row, int nBins, double dR_m, double az, double time)
{
    (void)kind; (void)row; (void)nBins; (void)dR_m; (void)az; (void)time;
    ((CaptureSink *)user)->profiles++;
}

static void on_rdmap(void *user, const RdMap *rd)
{
    (void)rd;
    ((CaptureSink *)user)->rdMaps++;
}

static void on_antenna(void *user, double az, double time, uint32_t scan)
{
    CaptureSink *sink = user;
    sink->antennaUpdates++;
    sink->az = az;
    sink->time = time;
    sink->scan = scan;
}

/* Different I/Q values for every source channel and sample (including full-scale values). */
static int16_t iq_value(int ch, int sample, int q, int generation)
{
    unsigned k = 1103u * ch + 317u * sample + 65535u * q + 961u * generation;
    return (int16_t)((int)(k & 65535u) - 32768);
}

static void fill_input(PriData *pri, int generation)
{
    for (int c = 0; c < pri->nCh; c++)
        for (int j = 0; j < pri->nSamples; j++)
            for (int q = 0; q < 2; q++)
                pri->iq[2 * ((size_t)c * pri->nSamples + j) + q] = iq_value(c, j, q, generation);
}

static void check_input(const Processor *proc, const RadarConfig *cfg, uint32_t pulseNumber, int generation)
{
    const int channels = cfg->nChUsed > 0 ? cfg->nChUsed : cfg->nCh;
    for (int pulse = 0; pulse < N_PULSES; pulse++) {
        const PulseConfig *pc = &cfg->pulse[pulse];
        DbfInput input;
        int have = processor_dbf_input(proc, pulse, &input);
        CHECK(have == !!pc->enable, "capture availability of sub-pulse %d", pulse);
        if (!have) continue;
        CHECK(input.pulseNumber == pulseNumber && input.nChannels == channels && input.nSamples == pc->ddcCount,
              "capture metadata of sub-pulse %d", pulse);
        CHECK(input.re && input.im, "missing DBF input buffers");
        if (!input.re || !input.im || input.nChannels != channels || input.nSamples != pc->ddcCount) continue;
        for (int c = 0; c < channels; c++) {
            int source = cfg->chDbf ? cfg->chDbf[c] : c;
            for (int j = 0; j < input.nSamples; j++) {
                int sample = pc->ddcFirst + j;
                int inWindow = sample >= pc->rxFirst && sample < pc->rxFirst + pc->rxCount;
                float re = inWindow ? iq_value(source, sample, 0, generation) : 0;
                float im = inWindow ? iq_value(source, sample, 1, generation) : 0;
                size_t i = (size_t)c * input.nSamples + j;
                if (input.re[i] != re || input.im[i] != im) {
                    CHECK(0, "wrong DBF input for sub-pulse %d, channel %d, sample %d", pulse, c, j);
                    return;
                }
            }
        }
    }
}

static void test_capture(const char *path)
{
    RadarConfig cfg;
    char err[256];
    if (load_test_config(path, &cfg, err, sizeof err) != 0) {
        CHECK(0, "configuration %s: %s", path, err);
        return;
    }
    Processor *proc = processor_create(&cfg, 2);
    CHECK(proc != NULL, "create capture receiver");
    if (!proc) { radar_config_free(&cfg); return; }

    DbfInput view;
    for (int i = 0; i < N_PULSES; i++)
        CHECK(!processor_dbf_input(proc, i, &view), "no capture before the first PRI");
    PriData pri = { .nCh = cfg.nCh + 1, .nSamples = cfg.nDdc + 7, .ddcFs_Hz = (float)cfg.fsOut_Hz,
                    .scanNumber = 4, .staggerIndex = 1 };
    for (int i = 0; i < N_PULSES; i++) {
        const PulseConfig *pc = &cfg.pulse[i];
        if (!pc->enable) continue;
        uint32_t *idx = i == PULSE_SHORT ? pri.shortIdx : pri.longIdx;
        idx[0] = (uint32_t)pc->rxFirst + 1;
        idx[1] = (uint32_t)(pc->rxFirst + pc->rxCount);
    }
    size_t bytes = sizeof(int16_t) * 2 * (size_t)pri.nCh * pri.nSamples;
    pri.iq = malloc(bytes);
    if (!pri.iq) abort();
    CaptureSink sink = {0};
    ProcessorCallbacks cb = { .user = &sink, .antenna = on_antenna, .detections = on_detections,
                              .plot = on_plot, .track = on_track, .block = on_block,
                              .profile = on_profile, .rdmap = on_rdmap };
    processor_set_log(proc, LOG_BLOCKS);
    processor_set_profile(proc, PROFILE_MF, 0);
    processor_set_rdmap(proc, 1, 0, 0);
    const double alpha = cfg.alpha * 2.0;
    processor_set_cfar_alpha(proc, alpha);
    CHECK(processor_cfar_alpha(proc) == alpha && cfg.alpha != alpha, "runtime and design thresholds");
    fill_input(&pri, 0);
    pri.pulseNumber = 100;
    processor_process(proc, &pri, &cb);
    memset(pri.iq, 0, bytes);                    /* the input thread may now recycle its buffer */
    check_input(proc, &cfg, 100, 0);
    const int samples = pri.nSamples;
    pri.nSamples = cfg.nDdc - 1;
    pri.pulseNumber = 101;
    processor_process(proc, &pri, &cb);
    check_input(proc, &cfg, 100, 0);              /* an invalid PRI cannot replace the capture */
    pri.nSamples = samples;

    fill_input(&pri, 1);
    const int step = cfg.updateEvery;
    const int firstUpdate = ((cfg.cpiLength + step - 1) / step) * step;
    const int total = firstUpdate + step;
    for (int k = 1; k < total; k++) {
        pri.pulseNumber = (uint32_t)(100 + k);
        pri.time_s = k * cfg.meanPri_s;
        pri.az_deg = (float)(k % 360);
        processor_process(proc, &pri, &cb);
    }
    check_input(proc, &cfg, pri.pulseNumber, 1);
    for (int i = 0; i < N_PULSES; i++)
        CHECK(sink.emptyUpdates[i] == (cfg.pulse[i].enable ? 2 : 0), "CPI cadence of sub-pulse %d", i);

    if (cfg.scan2scan && cfg.nPrf >= 2) {
        pri.staggerIndex = 2;
        pri.scanNumber++;
        pri.pulseNumber++;
        pri.time_s += cfg.meanPri_s;
        processor_process(proc, &pri, &cb);
        CHECK(cfg.prfIndex == 1 && cfg.cpiLength == cfg.prf[1].cpiLength, "scan-to-scan PRF selection");
    }
    processor_flush(proc, &cb);
    ProcessorTiming tm;
    processor_timing(proc, &tm);
    CHECK(tm.pris == (uint64_t)(total + (cfg.scan2scan && cfg.nPrf >= 2)) && tm.rejected == 1, "PRI accounting");
    CHECK(sink.antennaUpdates == (int)tm.pris && sink.az == pri.az_deg && sink.time == pri.time_s &&
          sink.scan == pri.scanNumber, "antenna metadata follows only accepted PRIs");
    CHECK(!sink.plots && !sink.tracks && !sink.blockOutputs && !sink.profiles && !sink.rdMaps,
          "empty plot/track path and absent derived signal outputs");
    CHECK(tm.dbf_ms == 0 && tm.slc_ms == 0 && tm.mf_ms == 0 && tm.mti_ms == 0 && tm.doppler_ms == 0 &&
          tm.cfar_ms == 0 && tm.interp_ms == 0, "removed DSP stages must stay inactive");
    /* A packet gap restarts the extraction clock. An overload skip suppresses
     * only an extractor update; capture still replaces the previous samples. */
    if (!cfg.scan2scan) {
        processor_set_slow_time(proc, 0);
        pri.pulseNumber += 4;
        for (int k = 0; k < firstUpdate; k++) {
            pri.pulseNumber++;
            pri.time_s += cfg.meanPri_s;
            processor_process(proc, &pri, &cb);
        }
        processor_timing(proc, &tm);
        CHECK(tm.updates == 2 && tm.skipped == 1, "gap and skipped update");
        check_input(proc, &cfg, pri.pulseNumber, 1);
        processor_set_slow_time(proc, 1);
        for (int k = 0; k < step; k++) {
            pri.pulseNumber++;
            pri.time_s += cfg.meanPri_s;
            processor_process(proc, &pri, &cb);
        }
        processor_timing(proc, &tm);
        CHECK(tm.updates == 3 && tm.skipped == 1, "extractor clock resumed");
    }
    free(pri.iq);
    processor_destroy(proc);
    radar_config_free(&cfg);
}

/* Malformed compiled descriptors must fail before any coefficients are read. */
static void test_bad_catalog_record(void)
{
    RadarCatalog catalog = *radar_catalog();
    RadarCatalogMode mode = catalog.modes[0];
    RadarCatalogRecord record = mode.records[0];
    catalog.activeMode = mode.number;
    catalog.activeName = mode.name;
    catalog.modes = &mode;
    catalog.modeCount = 1;
    mode.records = &record;
    mode.recordCount = 1;

    RadarConfig decoded;
    char err[256] = "";
    record.values.count = SIZE_MAX;
    CHECK(radar_config_load_mode(&catalog, mode.number, &decoded, err, sizeof err) == -1 &&
          strstr(err, "invalid numeric storage"), "reject a compiled payload count mismatch: %s", err);
    record.rows = record.cols = UINT32_MAX;
    CHECK(radar_config_load_mode(&catalog, mode.number, &decoded, err, sizeof err) == -1 &&
          strstr(err, "invalid compiled record"), "reject unrepresentable compiled dimensions: %s", err);

    const double iq[] = {0, 0};
    record = (RadarCatalogRecord){"W", 1, 1, 1, {.format = RADAR_F64, .count = 2, .data = iq}};
    CHECK(radar_config_load_mode(&catalog, mode.number, &decoded, err, sizeof err) == -1 &&
          strstr(err, "invalid numeric storage"), "require complex int16 for native DBF weights: %s", err);
    const char *names[] = {"short_taps", "long_taps"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        strcpy(record.name, names[i]);
        CHECK(radar_config_load_mode(&catalog, mode.number, &decoded, err, sizeof err) == -1 &&
              strstr(err, "invalid numeric storage"), "reject floating-point %s in the header: %s", record.name, err);
    }
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        if (!strcmp(argv[1], "--embedded")) test_bad_catalog_record();
        test_capture(argv[1]);
        test_cfar_pfa(argv[1]);
    } else {
        test_extractor();
        test_extractor_random();
    }
    if (failures) printf("%d FAILURE(S)\n", failures);
    return failures ? 1 : 0;
}
