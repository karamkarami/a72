% RUN_ALL_TESTS  Run every test of the radar simulator and print a summary.
%   The six-target tests take about 35 minutes each in Octave 8.4 on a
%   4-vCPU VM. Each writes about 18 GB of raw data (output/test_<mode>/raw_pulses),
%   checks it and deletes it again (call test_six_targets(mode, true) to keep
%   the files). When the Linux receiver is built, the integration tests
%   check live DDC capture and replay, including across scans, with empty
%   plot and track outputs. The 48-element MATLAB scenario tests can take
%   several hours in Octave.
%   The PPI tests need graphics: in Octave without a display run
%   xvfb-run octave --no-gui --eval run_all_tests (octave-cli has no
%   graphics toolkit: the interactive PPI test is skipped, the other tests
%   run without the PPI).

testDir = fileparts(mfilename('fullpath'));
rootDir = fileparts(testDir);
addpath(testDir, rootDir, fullfile(rootDir, 'src'));
tests = cell(0, 2);                                  % {name, test function} in the order they run

for mode = {'fixed', 'staggered'}
    for pulse = {'short', 'long'}
        tests(end+1, :) = {sprintf('SNR budget (%s PRF, %s pulse)', mode{1}, pulse{1}), ...
                           @() test_snr_budget(mode{1}, pulse{1})}; %#ok<SAGROW>
    end
end
tests(end+1, :) = {'SNR budget (fixed PRF, long pulse, P4 phase code)', ...
                   @() test_snr_budget('fixed', 'long', 'phasecode')};
tests(end+1, :) = {'SNR budget (fixed PRF, long pulse, P4 phase code, mismatch filter)', ...
                   @() test_snr_budget('fixed', 'long', 'phasecode', 48, 2e6, 'mismatch')};
tests(end+1, :) = {'SNR budget (single element, no beamforming)', @() test_snr_budget('fixed', 'short', 'lfm', 1)};
for pulse = {'short', 'long'}
    tests(end+1, :) = {sprintf('SNR budget (4 MHz DDC output, %s pulse)', pulse{1}), ...
                       @() test_snr_budget('fixed', pulse{1}, 'lfm', 48, 4e6)}; %#ok<SAGROW>
end

tests(end+1, :) = {'Receiver configuration C header', @test_receiver_config_header};
tests(end+1, :) = {'UDP streaming of the DDC output', @test_udp_stream};
tests(end+1, :) = {'VBDR stream and board commands', @test_vbdr};
tests(end+1, :) = {'DDC recording and replay over UDP with the PRI timing', @test_ddc_replay};
tests(end+1, :) = {'DDC file generation with parfor (generate_ddc_files)', @test_generate_ddc};
tests(end+1, :) = {'Phase codes: matched and mismatch filters (and the C core test)', @test_phase_code};
tests(end+1, :) = {'Configuration edge cases (sectors, invalid settings, handover)', @test_setup};
tests(end+1, :) = {'Radar modes (8), one sub-pulse per PRI, scan-to-scan PRF, lowest CFAR threshold', @test_modes};
tests(end+1, :) = {'CFAR detectors (CA, GO, SO, OS, CE) x windows (2-D, range, Doppler), edges, range interval', @test_cfar};
tests(end+1, :) = {'Windows (range, Doppler, NUFFT), NUFFT of the staggered PRF, elements used (DBF, SLC)', @test_processing_options};
tests(end+1, :) = {'Sidelobe canceller (QRD-SMI, QRD-RLS, NLMS), noise jammers (MATLAB and C), weak target behind a jammer', @test_slc};
tests(end+1, :) = {'EKF tracker 3-D and 2-D (and the C tracker when built)', @test_tracker};
tests(end+1, :) = {'PMBM tracker with IMM-UKF 3-D and 2-D: maneuvers, acceleration, clutter, close targets', @test_tracker_pmbm};
tests(end+1, :) = {'TOMHT tracker (k-best, N-scan) with IMM-UKF: the PMBM cases (and the C tracker)', @test_tracker_tomht};
tests(end+1, :) = {'Options: sub-pulses on/off and carriers, CPI mode, MTI range, MF/Doppler recordings, video floor', ...
                   @test_new_options};
tests(end+1, :) = {'Peak interpolation of the detections (Doppler, elevation)', @test_peak_interpolation};
tests(end+1, :) = {'Clutter filter option: canceller or FIR filter from a .mat file', @test_mti_fir};
tests(end+1, :) = {'Interactive PPI (data tips, zoom, pan, filters)', @test_ppi_interactive};
tests(end+1, :) = {'No ghost of the short-pulse echo (same IF)', @test_short_pulse_ghost};
tests(end+1, :) = {'170 MHz challenges (overload, eclipsed echoes, blind speeds, resolution, load)', @test_vhf_challenges};
tests(end+1, :) = {'Clutter: CNR, terrain types (mountain, hill, desert, sea), shadowing, overload, one CPI per terrain', @test_clutter};
for mode = {'fixed', 'staggered'}
    tests(end+1, :) = {sprintf('Six targets with clutter (%s PRF)', mode{1}), ...
                       @() test_six_targets(mode{1}, true, false)}; %#ok<SAGROW>
end
tests(end+1, :) = {'Thirteen challenging targets in the terrain clutter, 3 scans: plots and tracks (fixed PRF)', ...
                   @() test_scenarios('challenge')};
tests(end+1, :) = {'Thirteen challenging targets, 3 scans, PMBM tracker (IMM-UKF), 48 elements (3-D)', ...
                   @() test_scenarios('challenge', 'method', 'pmbm')};
tests(end+1, :) = {'Thirteen challenging targets, 3 scans, PMBM tracker (IMM-UKF), 1 element (2-D)', ...
                   @() test_scenarios('challenge', 'method', 'pmbm', 'nElements', 1)};
tests(end+1, :) = {'Ten random targets in the terrain clutter, 3 scans: plots and tracks (staggered PRF)', ...
                   @() test_scenarios('random', 'prf', 'staggered')};

receiverBin = fullfile(receiver_dir(), 'build', 'radar_receiver');
if isunix && exist(receiverBin, 'file')
    for mode = {'fixed', 'staggered', 'scan2scan'}
        tests(end+1, :) = {sprintf('Linux C receiver capture and replay (%s PRF)', mode{1}), ...
                           @() test_c_receiver(mode{1}, receiverBin, [], [], false, [], [], [], 1, ...
                           {'sim.sectors_deg', [20 20.2]})}; %#ok<SAGROW>
    end
    tests(end+1, :) = {'Linux C receiver with manual DDC layout and saved CFAR/tracker parameters', ...
                       @() test_c_receiver('staggered', receiverBin, 50023, 1, false, 'range', 'go', 'pmbm', 0, ...
                       {'prf.staggerSet', 3; 'wave.short.codeIndex', 2; 'wave.long.codeIndex', 4; ...
                        'rx.manualDdc', true; 'rx.nDdc', 1800; 'rx.ddcT0_s', 0; 'sim.sectors_deg', [20 20.2]})};
    tests(end+1, :) = {'Three scans of DDC capture with empty reports (fixed PRF)', ...
                       @() test_multi_scan('fixed', 3)};
    tests(end+1, :) = {'C DDC file generator radar_generate_ddc against generate_ddc_files (and the C receiver)', ...
                       @test_generate_ddc_c};
else
    fprintf('C receiver not built (%s): test_c_receiver skipped\n', receiverBin);
end

% A test that stops with an error counts as failed; the others still run.
passed = false(1, size(tests, 1));
for i = 1:size(tests, 1)
    try
        passed(i) = tests{i, 2}();
    catch err
        fprintf('%s: ERROR %s\n', tests{i, 1}, err.message);
    end
end

fprintf('\n===== Test summary =====\n');
for i = 1:size(tests, 1)
    if passed(i), s = 'PASS'; else, s = 'FAIL'; end
    fprintf('%-66s %s\n', tests{i, 1}, s);
end
