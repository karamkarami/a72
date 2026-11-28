function [ok, cmp] = test_c_receiver(prfMode, receiverBin, port, targetIdx, replayOnly, cfarMethod, cfarType, trackMethod, radarMode, overrides)
%TEST_C_RECEIVER  Stream simulated DDC data to the Linux receiver and replay the recording.
%   Both passes must receive the expected PRIs and produce header-only plot
%   and track reports. PRF, CFAR, tracker and mode parameters still go
%   through the usual configuration export. targetIdx selects the simulated
%   target sectors (default: all six); replayOnly uses an existing recording.
%   Needs a POSIX shell to start the live receiver.

if nargin < 1, prfMode = 'fixed'; end
root = fileparts(fileparts(mfilename('fullpath')));
addpath(root, fullfile(root, 'src'));
if nargin < 2 || isempty(receiverBin)
    receiverBin = fullfile(receiver_dir(), 'build', 'radar_receiver');
end
if nargin < 3 || isempty(port), port = 50000 + strcmp(prfMode, 'staggered'); end
if nargin < 4, targetIdx = []; end
if nargin < 5, replayOnly = false; end
if nargin < 6 || isempty(cfarMethod), cfarMethod = '2d'; end
if nargin < 7 || isempty(cfarType), cfarType = 'ca'; end
if nargin < 8 || isempty(trackMethod), trackMethod = 'ekf'; end
if nargin < 9 || isempty(radarMode), radarMode = 1; end
if nargin < 10, overrides = cell(0, 2); end
if ~exist(receiverBin, 'file')
    error('C receiver %s not found: build it first (radar_receiver_linux/README.md)', receiverBin);
end

%% Configuration: the six-target scenario, DDC output streamed over UDP
cfg = lfm_mode_config();
if radarMode ~= 1
    cfg.modes.available = unique([cfg.modes.available(:).', radarMode]);
    cfg.modes.active = radarMode;
    cfg = apply_radar_mode(cfg);
end
cfg.prf.mode        = prfMode;
cfg.cfar.method     = cfarMethod;
cfg.cfar.type       = cfarType;
cfg.track.method    = trackMethod;
cfg.clutter.enable  = true;
if isempty(cfg.wave.long.rxEnd_s), cfg.rx.maxRange_m = 50e3; end   % (a set window keeps its end)
for j = 1:size(overrides, 1)
    parts = strsplit(overrides{j, 1}, '.');
    cfg = setfield(cfg, parts{:}, overrides{j, 2});
end
cfg.targets         = six_targets_scenario();
if strcmp(prfMode, 'scan2scan'), cfg.sim.nScans = 2; end   % the second scan has the second PRF
modeTag = '';  if radarMode ~= 1, modeTag = sprintf('_mode%d', radarMode); end
if ~isempty(overrides), modeTag = [modeTag '_custom']; end
cfg.io.outFolder    = fullfile(root, 'output', ['c_receiver_' prfMode '_' cfarType '_' cfarMethod '_' trackMethod modeTag]);
cfg.io.saveRaw      = false;
cfg.display.enable  = false;
cfg.udp.enable      = true;
cfg.udp.port        = port;
if isempty(overrides) || ~any(strcmp(overrides(:, 1), 'sim.sectors_deg'))
    if isempty(targetIdx), targetIdx = 1:numel(cfg.targets); end
    cfg.sim.sectors_deg = target_sectors(setup_radar(cfg), cfg.targets(targetIdx));
end
out = cfg.io.outFolder;
if ~exist(out, 'dir'), mkdir(out); end

cfgFile  = fullfile(out, 'radar_config.bin');
recFile  = fullfile(out, 'ddc_stream.rec');
plotsC   = fullfile(out, 'plots_c_live.csv');
plotsR   = fullfile(out, 'plots_c_replay.csv');
tracksC  = fullfile(out, 'tracks_c_live.csv');
tracksR  = fullfile(out, 'tracks_c_replay.csv');
liveLog  = fullfile(out, 'receiver_live.log');
replayLog = fullfile(out, 'receiver_replay.log');
doneFile = fullfile(out, 'receiver_live.done');
sched = pulse_schedule(setup_radar(cfg));
nExpected = sum(sched.active);
export_receiver_config(cfg, cfgFile);
ok = true;
if ~replayOnly
    for f = {recFile, plotsC, tracksC, doneFile}
        if exist(f{1}, 'file'), delete(f{1}); end
    end
    %% Live: start the receiver, run the simulation, wait for the receiver
    cmd = sprintf(['("%s" --config "%s" --port %d --record "%s" --plots-csv "%s" --tracks-csv "%s" ' ...
                   '--idle-timeout 5 --quiet > "%s" 2>&1; echo $? > "%s") &'], receiverBin, cfgFile, port, recFile, ...
                  plotsC, tracksC, liveLog, doneFile);
    system(cmd);
    pause(2);                                       % the receiver opens its socket
    run_radar_sim(cfg);
    tWait = tic;
    while ~exist(doneFile, 'file') && toc(tWait) < 120
        pause(1);
    end
    if ~exist(doneFile, 'file')
        error('The C receiver did not stop (see %s)', liveLog);
    end
    ok = str2double(strtrim(fileread(doneFile))) == 0 && ...
         check_receiver_capture(fileread(liveLog), nExpected, plotsC, tracksC);
end

if ~exist(recFile, 'file'), error('No recording in %s', out); end
for f = {plotsR, tracksR}
    if exist(f{1}, 'file'), delete(f{1}); end
end
status = system(sprintf(['"%s" --config "%s" --replay "%s" --plots-csv "%s" --tracks-csv "%s" ' ...
                         '--quiet > "%s" 2>&1'], receiverBin, cfgFile, recFile, plotsR, tracksR, replayLog));
logText = fileread(replayLog);
[replayOk, cmp.nPri] = check_receiver_capture(logText, nExpected, plotsR, tracksR);
cmp.ok = ok && status == 0 && replayOk;
ok = cmp.ok;
if ~ok, fprintf('%s', logText); end
end
