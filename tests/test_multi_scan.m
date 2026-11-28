function [ok, out] = test_multi_scan(prfMode, nScans, buildDir, replayOnly, trackMethod, cfarType)
%TEST_MULTI_SCAN  Check DDC capture and empty downstream reports across scan boundaries.
%   Generates nScans of DDC files, streams them to the Linux receiver and
%   replays its recording. replayOnly reuses an existing recording.
%   trackMethod and cfarType select the legacy configuration parameters.

if nargin < 1 || isempty(prfMode), prfMode = 'fixed'; end
if nargin < 2 || isempty(nScans), nScans = 3; end
if nargin < 4, replayOnly = false; end
if nargin < 5 || isempty(trackMethod), trackMethod = 'ekf'; end
if nargin < 6 || isempty(cfarType), cfarType = 'ca'; end
root = fileparts(fileparts(mfilename('fullpath')));
addpath(root, fullfile(root, 'src'));
if nargin < 3 || isempty(buildDir), buildDir = fullfile(receiver_dir(), 'build'); end
receiver = fullfile(buildDir, 'radar_receiver');
sender = fullfile(buildDir, 'radar_stream_send');
if ~exist(receiver, 'file') || ~exist(sender, 'file')
    error('C receiver not built in %s (radar_receiver_linux/README.md)', buildDir);
end

cfg = lfm_mode_config();
cfg.prf.mode = prfMode;
cfg.sim.nScans = nScans;
cfg.console.enable = false;
cfg.rx.maxRange_m = 50e3;
cfg.targets = six_targets_scenario();
cfg.display.enable = false;
cfg.io.saveRaw = false;
cfg.io.outFolder = fullfile(root, 'output', ['multi_scan_' prfMode]);
cfg.io.ddcFolder = fullfile(cfg.io.outFolder, 'ddc_pulses');
cfg.io.matFormat = '-v6';
cfg.track.method = trackMethod;
cfg.cfar.type = cfarType;
sys = setup_radar(cfg);
% A short sector in every scan covers scan transitions without generating
% hours of echoes solely to exercise the acquisition path.
cfg.sim.sectors_deg = [cfg.ant.az0_deg, cfg.ant.az0_deg + 0.5];
sys.cfg = cfg;
nExpected = sum(pulse_schedule(sys).active);
out.dir = cfg.io.outFolder;
files = struct('plots', fullfile(out.dir, 'plots.csv'), 'tracks', fullfile(out.dir, 'tracks.csv'), ...
               'log', fullfile(out.dir, 'receiver.log'), 'done', fullfile(out.dir, 'receiver.done'), ...
               'rec', fullfile(out.dir, 'stream.rec'));
cfgFile = fullfile(out.dir, 'radar_config.bin');

if ~replayOnly
    %% DDC files of all scans, sent to the receiver, which records them
    if exist(cfg.io.ddcFolder, 'dir'), delete(fullfile(cfg.io.ddcFolder, 'ddc_*.mat')); end
    if ~exist(out.dir, 'dir'), mkdir(out.dir); end
    t0 = tic;
    info = generate_ddc_files(cfg);
    fprintf('%d DDC files of %d scans in %.0f s (ADC samples at full scale: %.3f%%, worst PRI %.3f%%)\n', ...
            info.nFiles, nScans, toc(t0), 100*info.adcClipped.mean, 100*info.adcClipped.max);
    export_receiver_config(cfg, cfgFile);
    for f = struct2cell(files).', if exist(f{1}, 'file'), delete(f{1}); end, end
    port = 50300 + strcmp(prfMode, 'staggered');
    system(sprintf(['("%s" --config "%s" --port %d --record "%s" --plots-csv "" --idle-timeout 5 --quiet > "%s" 2>&1; ' ...
                    'echo $? > "%s") &'], receiver, cfgFile, port, files.rec, files.log, files.done));
    pause(2);
    [st, txt] = system(sprintf('"%s" "%s" --port %d --speed 0.05 --no-gaps --quiet', sender, cfg.io.ddcFolder, port));
    if st ~= 0, error('radar_stream_send failed: %s', txt); end
    t = tic;
    while ~exist(files.done, 'file') && toc(t) < 300, pause(1); end
    if ~exist(files.done, 'file') || str2double(strtrim(fileread(files.done))) ~= 0
        error('Live receiver failed or timed out (see %s)', files.log);
    end
    delete(fullfile(cfg.io.ddcFolder, 'ddc_*.mat'));
end

if replayOnly, export_receiver_config(cfg, cfgFile); end
for f = {files.plots, files.tracks}
    if exist(f{1}, 'file'), delete(f{1}); end
end
[st, rtxt] = system(sprintf(['"%s" --config "%s" --replay "%s" --plots-csv "%s" ' ...
                             '--tracks-csv "%s" --no-skip --quiet 2>&1'], ...
                             receiver, cfgFile, files.rec, files.plots, files.tracks));
[ok, out.nPri] = check_receiver_capture(rtxt, nExpected, files.plots, files.tracks);
ok = st == 0 && ok;
fprintf('Multi-scan capture (%s PRF, %d scans): %s\n', prfMode, nScans, ternary(ok, 'PASS', 'FAIL'));
if ~ok, fprintf('%s', rtxt); end
end

function s = ternary(c, a, b)
if c, s = a; else, s = b; end
end
