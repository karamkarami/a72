function export_receiver_config(cfg, fileName)
%EXPORT_RECEIVER_CONFIG  Write the Linux receiver configuration.
%   EXPORT_RECEIVER_CONFIG(cfg, fileName) preserves the complete receiver
%   configuration, including parameters for the disabled processing blocks.
%   The default destination is radar_receiver_linux/config/radar_config.h.
%   The C11 catalog cfg contains the general settings, the selected mode
%   number and name, and the source settings and receiver records of every
%   mode in cfg.modes.available. The caller's settings for the current mode
%   are retained. An explicit .bin outputs its legacy receiver records.
%
%   Binary file format (little-endian): 8 bytes 'RADRXCFG', uint32 version (2),
%   uint32 number of records, then per record: char name[32] (zero padded),
%   uint32 type (0 = real, 1 = complex), uint32 rows, uint32 cols, and
%   rows*cols doubles in column-major order (complex: re, im pairs).

root = fileparts(mfilename('fullpath'));
addpath(root, fullfile(root, 'src'));
if nargin < 1, cfg = radar_config(); end
if nargin < 2 || isempty(fileName)
    fileName = fullfile(receiver_dir(), 'config', 'radar_config.h');
end
[folder, ~, extension] = fileparts(fileName);
if isempty(folder), folder = '.'; end
if ~exist(folder, 'dir'), mkdir(folder); end
if exist(fileName, 'dir'), error('Expected a file path, got directory %s', fileName); end

% Write beside the destination. An interrupted or failed export keeps the last header.
temporary = tempname(folder);
fid = fopen(temporary, 'wb', 'ieee-le');
if fid < 0, error('Cannot write %s', fileName); end
cleanup = onCleanup(@() remove_temporary(temporary));
try
    if strcmpi(extension, '.bin')
        write_binary(fid, receiver_config_records(cfg));
    else
        write_receiver_config_header(fid, cfg, root);
    end
    [message, number] = ferror(fid);
    if number, error('Cannot write %s: %s', fileName, message); end
catch err
    fclose(fid);
    rethrow(err);
end
if fclose(fid) ~= 0, error('Cannot finish writing %s', fileName); end
if exist('OCTAVE_VERSION', 'builtin')
    % Octave's movefile invokes the shell; rename handles literal paths and replaces atomically.
    [status, message] = rename(temporary, fileName);
    ok = status == 0;
else
    [ok, message] = movefile(temporary, fileName, 'f');
end
if ~ok, error('Cannot replace %s: %s', fileName, message); end
fprintf('Receiver configuration written to %s\n', fileName);
end

function remove_temporary(file)
if exist(file, 'file'), delete(file); end
end

function write_binary(fid, r)
fwrite(fid, 'RADRXCFG', 'char');
fwrite(fid, [2 numel(r)], 'uint32');
for i = 1:numel(r)
    name = r{i}{1};
    isCplx = ~isreal(r{i}{2});                 % before double(): it drops the complex flag of a
    value = double(r{i}{2});                   % value without imaginary part (real phase code)
    nameBytes = zeros(1, 32);
    nameBytes(1:numel(name)) = double(name);
    fwrite(fid, nameBytes, 'uint8');
    fwrite(fid, [isCplx, size(value, 1), size(value, 2)], 'uint32');
    if ~isCplx
        fwrite(fid, value(:), 'double');
    else
        fwrite(fid, [real(value(:)).'; imag(value(:)).'], 'double');
    end
end
end
