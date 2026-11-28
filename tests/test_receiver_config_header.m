function ok = test_receiver_config_header()
%TEST_RECEIVER_CONFIG_HEADER  Check the actual C initializers and record dimensions.
tests = fileparts(mfilename('fullpath'));
root = fileparts(tests);
addpath(root, fullfile(root, 'src'));
folder = [tempname() ' receiver''s $config'];   % exercise literal paths through both export and compilation
mkdir(folder);
cleanup = onCleanup(@() rmdir(folder, 's'));
header = fullfile(folder, 'radar_config.h');
binary = fullfile(folder, 'original.bin');
settings = radar_config();
export_receiver_config(settings, header);
export_receiver_config(settings, binary);
text = fileread(header);
assert(~isempty(strfind(text, 'static const RadarConfigParameters cfg = {')));
assert(~isempty(strfind(text, ['.nCh = ' num2str(settings.ant.nElements) ','])));
assert(~isempty(strfind(text, 'S(nCh)')));

% On Linux, compile that exact header and compare every field, shape and payload.
if isunix && system('command -v cc >/dev/null 2>&1') == 0
    compiled = fullfile(folder, 'compiled.bin');
    source = fullfile(tests, 'receiver_header_probe.c');
    command = ['cd ' shell_quote(folder) ' && cc -I. -std=c11 -pedantic-errors -Wall -Wextra -Werror ' ...
               shell_quote(source) ' -o probe && ./probe compiled.bin'];
    [status, output] = system(command);
    assert(status == 0, ['C11 header probe failed: ' output]);
    assert(isequal(read_bytes(compiled), read_bytes(binary)), 'Compiled C fields differ from the MATLAB binary records');
else
    fprintf('  Compiler round-trip skipped (requires a Unix C11 compiler).\n');
end

% Shape and exceptional literals that do not all occur in the default radar configuration.
fid = fopen(header, 'w');
assert(fid >= 0);
records = {{'signedZero', -0.0}, {'limits', [Inf, -Inf, NaN]}, {'empty', zeros(0, 3)}, ...
           {'extremes', [realmax, realmin]}, {'scalarIQ', complex(2, -1)}, {'matrixIQ', complex([1 3; 2 4], [5 7; 6 8])}};
write_receiver_config_header(fid, records);
assert(fclose(fid) == 0);
text = fileread(header);
for expected = {'.signedZero = -0.0,', 'INFINITY, -INFINITY, NAN', 'double empty[1]', ...
                '.empty = {0.0}', 'A(empty,0,0,3)', '1.7976931348623157e+308, 2.2250738585072014e-308', 'A(scalarIQ,1,1,1)', '2, -1', ...
                'A(matrixIQ,1,2,2)', '1, 5, 2, 6', '3, 7, 4, 8'}
    assert(~isempty(strfind(text, expected{1})), ['Missing from header: ' expected{1}]);
end
ok = true;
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
