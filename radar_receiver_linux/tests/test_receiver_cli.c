/* Replay one complete CPI through the Linux receiver, then read the capture as a DDC file. */
#define _XOPEN_SOURCE 700
#include "ddc_files.h"
#include "mat_file.h"
#include "radar_rx.h"

#include <errno.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

static void write_capture(const RadarConfig *cfg, DdcPri *pulse)
{
    pulse->nSamples = cfg->nDdc;
    pulse->nCh = cfg->nCh;
    pulse->scanNumber = 2;
    pulse->az_deg = 15.5f;
    pulse->staggerIndex = 1;
    pulse->ddcFs_Hz = (float)cfg->fsOut_Hz;
    pulse->ddcT0_s = (float)cfg->ddcT0_s;
    for (int i = 0; i < N_PULSES; i++) {
        const PulseConfig *window = &cfg->pulse[i];
        uint32_t *idx = i == PULSE_SHORT ? pulse->shortIdx : pulse->longIdx;
        if (window->enable) {
            idx[0] = (uint32_t)window->rxFirst + 1;
            idx[1] = (uint32_t)(window->rxFirst + window->rxCount);
        }
    }

    const size_t nValues = (size_t)pulse->nCh * pulse->nSamples * 2;
    pulse->iq = malloc(nValues * sizeof *pulse->iq);
    size_t bytes;
    const int packets = ddc_datagram_count(pulse, 1400, &bytes);
    unsigned char *data = malloc(bytes);
    uint32_t *lengths = malloc((size_t)packets * sizeof *lengths);
    CHECK(pulse->iq && data && lengths);
    FILE *file = fopen("capture.rec", "wb");
    CHECK(file);
    for (int i = 1; i <= cfg->cpiLength; i++) {
        pulse->pulseNumber = (uint32_t)i;
        pulse->time_s = i * cfg->meanPri_s;
        for (size_t j = 0; j < nValues; j++)
            pulse->iq[j] = (int16_t)((int)((17 * j + 31 * i) % 65536) - 32768);
        CHECK(ddc_make_datagrams(pulse, 1400, data, lengths) == packets);
        size_t offset = 0;
        for (int k = 0; k < packets; k++) {
            CHECK(fwrite(&lengths[k], sizeof lengths[k], 1, file) == 1);
            CHECK(fwrite(data + offset, 1, lengths[k], file) == lengths[k]);
            offset += lengths[k];
        }
    }
    CHECK(fclose(file) == 0);
    free(lengths);
    free(data);
}

static void check_csv(const char *path, const char *first_columns)
{
    char line[512];
    FILE *file = fopen(path, "r");
    CHECK(file && fgets(line, sizeof line, file));
    CHECK(strncmp(line, first_columns, strlen(first_columns)) == 0);
    CHECK(fgetc(file) == EOF && !ferror(file));
    fclose(file);
}

static int remove_entry(const char *path, const struct stat *st, int kind, struct FTW *info)
{
    (void)st; (void)kind; (void)info;
    return remove(path);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2 || argc == 3);  /* CTest passes absolute paths. */
    const int embedded = argc == 2;
    const char *source = embedded ? "config/radar_config.h (embedded)" : argv[2];
    char dir[] = "receiver-cli-XXXXXX", err[256], path[128];
    RadarConfig cfg;
    if (embedded) {
        CHECK(radar_config_load_default(&cfg, err, sizeof err) == 0);
        CHECK(cfg.nCh == 24 && cfg.nChUsed == 24 && cfg.nBeams == 20);
    } else {
        CHECK(radar_config_load(argv[2], &cfg, err, sizeof err) == 0);
    }
    CHECK(mkdtemp(dir) && chdir(dir) == 0);
    fprintf(stderr, "CLI test output in %s/\n", dir);
    /* Hard-link the executable alone into the empty working directory. */
    CHECK(link(argv[1], "receiver") == 0);
    DdcPri sent = {0}, received = {0};
    write_capture(&cfg, &sent);

    const pid_t child = fork();
    CHECK(child >= 0);
    if (child == 0) {
        if (!freopen("receiver.log", "w", stderr)) _exit(1);
        char *args[] = {"./receiver", "--format", "rddc", "--no-board", "--replay", "capture.rec",
                        "--threads", "1", "--update-every", "1", "--log-dir", ".", "--log-name", "run",
                        "--log-blocks", "ddc,mf", "--plots-csv", "plots.csv", "--detections-csv", "detections.csv",
                        "--tracks-csv", "tracks.csv", embedded ? NULL : "--config", argv[2], NULL};
        execv(args[0], args);
        perror("exec receiver");
        _exit(1);
    }
    int status;
    CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);

    FILE *log = fopen("receiver.log", "r");
    CHECK(log);
    int pris = -1, updates = -1, foundSource = 0;
    char line[1024];
    while (fgets(line, sizeof line, log)) {
        if (strncmp(line, "Configuration: ", 15) == 0) {
            line[strcspn(line, "\r\n")] = '\0';
            foundSource = strcmp(line + 15, source) == 0;
        }
        sscanf(line, "PRIs processed: %d (%d CPI updates)", &pris, &updates);
    }
    fclose(log);
    CHECK(foundSource && pris == cfg.cpiLength && updates > 0);

    snprintf(path, sizeof path, "run/ddc/ddc_%07u.mat", (unsigned)sent.pulseNumber);
    CHECK(ddc_load(path, &received, err, sizeof err) == 0);
    CHECK(received.pulseNumber == sent.pulseNumber && received.scanNumber == sent.scanNumber);
    CHECK(received.time_s == sent.time_s && received.az_deg == sent.az_deg);
    CHECK(received.nSamples == sent.nSamples && received.nCh == sent.nCh);
    CHECK(memcmp(sent.iq, received.iq, (size_t)sent.nSamples * sent.nCh * 2 * sizeof *sent.iq) == 0);
    snprintf(path, sizeof path, "run/mf/mf_%07u.mat", (unsigned)sent.pulseNumber);
    CHECK(access(path, F_OK) == -1 && errno == ENOENT);
    check_csv("plots.csv", "time_s,az_deg,");
    check_csv("detections.csv", "pulseNumber,pulse,");
    check_csv("tracks.csv", "id,confirmed,");

    MatFile parameters = {0};
    CHECK(mat_load("run/radar_parameters.mat", &parameters, err, sizeof err) == 0);
    const MatVar *config = mat_get(&parameters, "params");
    const MatVar *interval = mat_field(mat_field(config, "slowTime"), "updateEvery");
    CHECK(interval && interval->numel == 1 && interval->re && interval->re[0] == 1);
    if (embedded) {
        const MatVar *antenna = mat_field(config, "antenna");
        const MatVar *weights = mat_field(antenna, "W");
        CHECK(weights && weights->rows == 20 && weights->cols == 24);
    }
    mat_free(&parameters);
    ddc_free(&sent);
    ddc_free(&received);
    radar_config_free(&cfg);
    CHECK(chdir("..") == 0 && nftw(dir, remove_entry, 8, FTW_DEPTH | FTW_PHYS) == 0);
    return 0;
}
