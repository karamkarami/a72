/* The receive path ends at the DBF input buffers. Only PRI metadata advances
 * the extractor and tracker; each receives an empty measurement list. */
#include "radar_rx.h"
#include "extractor.h"
#include "tracker.h"

#include <math.h>
#include <stdlib.h>

typedef struct {
    float *re, *im;             /* [DBF channel][sample] */
    int nSamples;
    int srcFirst, dstFirst, count;
    Extractor extractor;
} PulseInput;

struct Processor {
    const RadarConfig *cfg;
    int nChannels;
    PulseInput input[N_PULSES];
    Tracker tracker;
    int havePulse, cpiCount, updatePhase, updatesEnabled;
    uint32_t lastPulse;
    double lastTime, alpha;
    ProcessorTiming timing;
};

/* Copy only the intersection of the DDC segment and the receive window.
 * Its padding stays zero for the lifetime of this configuration. */
static int init_input(PulseInput *input, const PulseConfig *pc, const RadarConfig *cfg, int nChannels)
{
    const int64_t segmentEnd = (int64_t)pc->ddcFirst + pc->ddcCount;
    const int64_t windowEnd = (int64_t)pc->rxFirst + pc->rxCount;
    const int first = pc->ddcFirst > pc->rxFirst ? pc->ddcFirst : pc->rxFirst;
    const int64_t end = segmentEnd < windowEnd ? segmentEnd : windowEnd;
    if (pc->rxFirst < 0 || windowEnd > cfg->nDdc || end <= first ||
        (size_t)pc->ddcCount > SIZE_MAX / sizeof(float) / (size_t)nChannels)
        return 0;
    input->nSamples = pc->ddcCount;
    input->srcFirst = first;
    input->dstFirst = first - pc->ddcFirst;
    input->count = (int)(end - first);
    size_t length = (size_t)nChannels * pc->ddcCount;
    input->re = calloc(length, sizeof(float));
    input->im = calloc(length, sizeof(float));
    extractor_init(&input->extractor, cfg->nfft, cfg->minHits, cfg->maxMiss);
    input->extractor.nBeams = cfg->nBeams;
    return input->re && input->im;
}

Processor *processor_create(const RadarConfig *cfg, int nThreads)
{
    (void)nThreads;
    const int nChannels = cfg->nChUsed > 0 ? cfg->nChUsed : cfg->nCh;
    if (nChannels <= 0 || cfg->cpiLength <= 0 || cfg->updateEvery <= 0) return NULL;
    Processor *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->cfg = cfg;
    p->nChannels = nChannels;
    p->updatesEnabled = 1;
    p->alpha = cfg->alpha;
    for (int i = 0; i < N_PULSES; i++) {
        if (cfg->pulse[i].enable && !init_input(&p->input[i], &cfg->pulse[i], cfg, nChannels)) {
            processor_destroy(p);
            return NULL;
        }
    }
    if (cfg->trackEnable) tracker_init(&p->tracker, cfg);
    return p;
}

void processor_destroy(Processor *p)
{
    if (!p) return;
    for (int i = 0; i < N_PULSES; i++) {
        free(p->input[i].re);
        free(p->input[i].im);
        extractor_free(&p->input[i].extractor);
    }
    tracker_free(&p->tracker);
    free(p);
}

int processor_dbf_input(const Processor *p, int pulse, DbfInput *out)
{
    if (!out) return 0;
    *out = (DbfInput){0};
    if (!p || !p->havePulse || pulse < 0 || pulse >= N_PULSES || !p->input[pulse].re) return 0;
    const PulseInput *input = &p->input[pulse];
    *out = (DbfInput){p->nChannels, input->nSamples, p->lastPulse, input->re, input->im};
    return 1;
}

void processor_set_slow_time(Processor *p, int enabled)
{
    p->updatesEnabled = enabled;
}

/* Legacy output selections have no producer in the capture-only receiver. */
void processor_set_profile(Processor *p, int kind, int beam)
{
    (void)p; (void)kind; (void)beam;
}

void processor_set_rdmap(Processor *p, int enabled, int beam, double minPeriod_s)
{
    (void)p; (void)enabled; (void)beam; (void)minPeriod_s;
}

void processor_set_log(Processor *p, int mask)
{
    (void)p; (void)mask;
}

void processor_set_cfar_alpha(Processor *p, double alpha)
{
    if (alpha > 0.0 && isfinite(alpha)) p->alpha = alpha;
}

double processor_cfar_alpha(const Processor *p)
{
    return p->alpha;
}

void processor_timing(const Processor *p, ProcessorTiming *t)
{
    *t = p->timing;
}

int processor_threads(const Processor *p)
{
    (void)p;
    return 1;
}

static int pri_matches_config(const RadarConfig *cfg, const PriData *pri)
{
    const int need = cfg->chNeeded > 0 ? cfg->chNeeded : cfg->nCh;
    if (!pri->iq || pri->nCh < need || pri->nSamples < cfg->nDdc) return 0;
    const uint32_t *idx[N_PULSES] = {pri->shortIdx, pri->longIdx};
    for (int i = 0; i < N_PULSES; i++) {
        const PulseConfig *pc = &cfg->pulse[i];
        if (!pc->enable) continue;
        if (idx[i][0] != (uint32_t)pc->rxFirst + 1 || idx[i][1] != (uint32_t)pc->rxFirst + pc->rxCount)
            return 0;
    }
    return fabs(pri->ddcFs_Hz - cfg->fsOut_Hz) <= 1e-3 * cfg->fsOut_Hz;
}

static void capture_input(PulseInput *input, const PriData *pri, const int *channels, int nChannels)
{
    for (int c = 0; c < nChannels; c++) {
        const int channel = channels ? channels[c] : c;
        const int16_t *src = pri->iq + 2 * ((size_t)channel * pri->nSamples + input->srcFirst);
        float *re = input->re + (size_t)c * input->nSamples + input->dstFirst;
        float *im = input->im + (size_t)c * input->nSamples + input->dstFirst;
        for (int k = 0; k < input->count; k++, src += 2) {
            re[k] = src[0];
            im[k] = src[1];
        }
    }
}

static void update_extractors(Processor *p, int flush, const ProcessorCallbacks *cb)
{
    for (int i = 0; i < N_PULSES; i++) {
        if (!p->cfg->pulse[i].enable) continue;
        if (!flush && cb && cb->detections) cb->detections(cb->user, i, NULL, 0);
        const double start = now_seconds();
        extractor_update(&p->input[i].extractor, NULL, 0, flush,
                         cb ? cb->plot : NULL, cb ? cb->user : NULL);
        p->timing.extract_ms += (now_seconds() - start) * 1e3;
    }
}

static void report_track(void *user, const Track *track, int plotIndex)
{
    const ProcessorCallbacks *cb = user;
    (void)plotIndex;
    cb->track(cb->user, track);
}

static void update_tracker(Processor *p, int flush, const ProcessorCallbacks *cb)
{
    if (!p->cfg->trackEnable || !p->havePulse) return;
    const double start = now_seconds();
    tracker_update(&p->tracker, NULL, 0, p->lastTime, flush, cb && cb->track ? report_track : NULL, (void *)cb);
    p->timing.track_ms += (now_seconds() - start) * 1e3;
}

void processor_flush(Processor *p, const ProcessorCallbacks *cb)
{
    update_extractors(p, 1, cb);
    update_tracker(p, 1, cb);
}

static void select_prf(Processor *p, const PriData *pri, const ProcessorCallbacks *cb)
{
    const RadarConfig *cfg = p->cfg;
    const int k = pri->staggerIndex >= 1 && pri->staggerIndex <= cfg->nPrf ? pri->staggerIndex - 1 : 0;
    if (k == cfg->prfIndex) return;
    if (p->havePulse) update_extractors(p, 1, cb);
    if (!radar_config_select_prf((RadarConfig *)cfg, k)) return;
    for (int i = 0; i < N_PULSES; i++) {
        p->input[i].extractor.nDop = cfg->nfft;
        p->input[i].extractor.minHits = cfg->minHits;
    }
    if (cfg->trackEnable) tracker_set_vr_span(&p->tracker, cfg);
    p->cpiCount = p->updatePhase = 0;
    p->timing.prfSwitches++;
}

void processor_process(Processor *p, const PriData *pri, const ProcessorCallbacks *cb)
{
    const RadarConfig *cfg = p->cfg;
    if (!pri_matches_config(cfg, pri)) {
        p->timing.rejected++;
        return;
    }
    if (p->havePulse && pri->pulseNumber != p->lastPulse + 1) {
        processor_flush(p, cb);
        p->cpiCount = p->updatePhase = 0;
    }
    if (cfg->scan2scan) select_prf(p, pri, cb);

    const double start = now_seconds();
    for (int i = 0; i < N_PULSES; i++) {
        if (cfg->pulse[i].enable) capture_input(&p->input[i], pri, cfg->chDbf, p->nChannels);
    }
    p->lastPulse = pri->pulseNumber;
    p->lastTime = pri->time_s;
    p->havePulse = 1;
    if (cb && cb->antenna) cb->antenna(cb->user, pri->az_deg, pri->time_s, pri->scanNumber);

    /* Preserve the extraction clock without allocating or filling a CPI. */
    if (p->cpiCount < cfg->cpiLength) p->cpiCount++;
    if (++p->updatePhase == cfg->updateEvery) p->updatePhase = 0;
    if (p->cpiCount == cfg->cpiLength && p->updatePhase == 0) {
        if (p->updatesEnabled) {
            update_extractors(p, 0, cb);
            p->timing.updates++;
        } else {
            p->timing.skipped++;
        }
    }
    update_tracker(p, 0, cb);
    p->timing.total_ms += (now_seconds() - start) * 1e3;
    p->timing.pris++;
}
