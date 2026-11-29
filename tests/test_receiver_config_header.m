function ok = test_receiver_config_header()
%TEST_RECEIVER_CONFIG_HEADER  Check the actual C initializers and record dimensions.
tests = fileparts(mfilename('fullpath'));
root = fileparts(tests);
addpath(root, fullfile(root, 'src'));
folder = [tempname() ' receiver''s $config'];   % exercise literal paths through both export and compilation
mkdir(folder);
priorPath = path;
cleanup = onCleanup(@() restore_test_environment(folder, priorPath));
header = fullfile(folder, 'radar_config.h');
settings = radar_config();
% A custom mode derives a value from a common field and defines an option
% that must not leak into other modes, even after MATLAB has run this mode.
modeFolder = fullfile(folder, 'modes');
mkdir(modeFolder);
fid = fopen(fullfile(modeFolder, 'radar_config_mode_7.m'), 'w');
assert(fid >= 0);
fprintf(fid, ['function cfg = radar_config_mode_7(cfg)\n' ...
    'cfg = radar_config_mode_1(cfg);\n' ...
    'cfg.modes.name = ''test_seven'';\n' ...
    'cfg.custom.onlySeven = cfg.board.port + 7;\nend\n']);
assert(fclose(fid) == 0);
addpath(modeFolder, '-begin');
clear radar_config_mode_7;
settings.board.port = 30142;
settings.modes.available = [7 0 2];  % sparse IDs; delegated mode 1 is not itself available
settings.modes.active = 7;
settings = apply_radar_mode(settings);
settings.modes.active = 2;
settings = apply_radar_mode(settings);
assert(settings.custom.onlySeven == 30149);   % still in MATLAB; belongs only to mode 7
settings.ant.rpm = 12;              % an edit to the active mode survives export
settings.headerProbe.limits = [-0.0, Inf, -Inf, NaN, realmax, realmin];
export_receiver_config(settings, header);
assert(exist(header, 'file') == 2);
if isunix && system('command -v cc >/dev/null 2>&1') == 0
    source = fullfile(tests, 'receiver_header_probe.c');
    includes = fullfile(root, 'radar_receiver_linux', 'config');
    command = ['cd ' shell_quote(folder) ' && cc -I. -I' shell_quote(includes) ...
               ' -std=c11 -pedantic-errors -Wall -Wextra -Werror ' shell_quote(source) ' -o probe'];
    [status, output] = system(command);
    assert(status == 0, ['C11 catalog compilation failed: ' output]);
    for i = 1:numel(settings.modes.available)
        c = settings;
        id = settings.modes.available(i);
        if id ~= settings.modes.active
            c.modes.active = id;
            c = apply_radar_mode(c);
        end
        binary = fullfile(folder, 'expected.bin');
        compiled = fullfile(folder, 'compiled.bin');
        export_receiver_config(c, binary);
        command = sprintf('cd %s && ./probe %d %d %s %s %s', shell_quote(folder), ...
                          id, i - 1, shell_quote(c.modes.name), shell_quote(settings.modes.name), ...
                          shell_quote(compiled));
        [status, output] = system(command);
        assert(status == 0, sprintf('Compiled catalog lookup failed for mode %d: %s', id, output));
        assert(isequal(read_bytes(compiled), read_bytes(binary)), ...
               sprintf('Receiver records differ for mode %d', id));
    end
else
    fprintf('  Compiler round-trip skipped (requires a Unix C11 compiler).\n');
end
ok = true;
end

function restore_test_environment(folder, priorPath)
path(priorPath);
clear radar_config_mode_7;
rmdir(folder, 's');
end

function arg = shell_quote(path)
% A single quote inside a POSIX shell argument must be quoted outside the surrounding quotes.
quote = char(39);
arg = [quote strrep(path, quote, [quote '"' quote '"' quote]) quote];
end

function bytes = read_bytes(path)
fid = fopen(path, 'rb');
assert(fid >= 0);
cleanup = onCleanup(@() fclose(fid));
bytes = fread(fid, Inf, '*uint8');
end
