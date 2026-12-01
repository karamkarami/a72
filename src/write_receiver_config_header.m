function write_receiver_config_header(fid, cfg, root)
%WRITE_RECEIVER_CONFIG_HEADER  Export an editable native catalog, including each mode's defaults.
selection = radar_mode_check(cfg);
cfg.modes.available = selection.available;
cfg.modes.active = selection.active;
cfg.modes.name = selection.name;
ids = selection.available(:).';
active = selection.active;

% Mode files assign cfg.<path> fields. Read just those declarations to find
% ownership, then evaluate the actual mode against the complete common inputs.
% Comparing values alone would misclassify options identical across modes.
declared = {};
pending = ids;
seen = [];
while ~isempty(pending)
    id = pending(1);
    pending(1) = [];
    if ismember(id, seen), continue; end
    seen(end+1) = id; %#ok<AGROW>
    file = which(sprintf('radar_config_mode_%d', id));
    if isempty(file), error('Cannot find the definition of radar mode %d.', id); end
    source = fileread(file);
    % Ignore quoted strings and comments containing examples of assignments.
    source = regexprep(source, '(?ms)^[ \t]*%\{[ \t]*$.*?^[ \t]*%\}[ \t]*$', '');
    source = regexprep(source, '''(?:''''|[^''\r\n])*''|"(?:\"\"|[^"\r\n])*"|%[^\r\n]*', ' ');
    assignments = regexp(source, '(?:^|[;\n])[ \t]*cfg\.([a-zA-Z]\w*(?:\.[a-zA-Z]\w*)*)[ \t]*(?:\([^\n;]*?\)[ \t]*)?=(?!=)', 'tokens');
    for j = 1:numel(assignments), declared{end+1, 1} = assignments{j}{1}; end %#ok<AGROW>
    delegates = regexp(source, 'cfg\s*=\s*radar_config_mode_(\d+)\s*\(\s*cfg\s*\)', 'tokens');
    for j = 1:numel(delegates), pending(end+1) = str2double(delegates{j}{1}); end %#ok<AGROW>
end
declared = unique(declared);
allFields = flatten(cfg, '');
metadata = {'modes.active', 'modes.available', 'modes.name'};
common = ~ismember(allFields(:, 1), metadata);
for k = 1:numel(declared)
    prefix = [declared{k} '.'];
    common = common & ~strcmp(allFields(:, 1), declared{k}) & ~strncmp(allFields(:, 1), prefix, numel(prefix));
end
general = allFields(common, :);
base = collect_fields(general);
base.modes.available = cfg.modes.available;

fprintf(fid, ['/* Receiver configuration. Arrays are column-major. Fixed codes represent code * 2^exponent.\n' ...
              ' * DBF weights are signed IQ16 pairs. Compression taps always use signed fixed point. */\n' ...
              '#ifndef RADAR_CONFIG_H\n#define RADAR_CONFIG_H\n\n#include <math.h>\n' ...
              '#include "catalog_types.h"\n\n']);
generalChecksum = write_fields(fid, 'radar_general', general, root);
checksums = zeros(size(ids));
names = cell(size(ids));
for k = 1:numel(ids)
    id = ids(k);
    mode = base;
    mode.modes.active = id;
    mode = apply_radar_mode(mode);
    if id == active
        % A prior mode may have left extra fields in the caller's struct.
        % Keep its edits to active/common settings, excluding those leftovers.
        definition = flatten(mode, '');
        mode = collect_fields(allFields(ismember(allFields(:, 1), definition(:, 1)), :));
    end
    names{k} = mode.modes.name;
    fields = flatten(mode, '');
    settings = fields(~ismember(fields(:, 1), general(:, 1)) & ~ismember(fields(:, 1), metadata), :);
    checksums(k) = write_fields(fid, sprintf('radar_mode_%d_settings', id), settings, root);
    write_records(fid, id, receiver_config_records(mode));
end

fprintf(fid, 'static const RadarCatalogMode radar_modes[] = {\n');
for k = 1:numel(ids)
    id = ids(k);
    fprintf(fid, ['    {.number = %d, .name = %s,\n' ...
        '     .settings = {sizeof radar_mode_%d_settings / sizeof radar_mode_%d_settings[0], radar_mode_%d_settings, %.0fu},\n' ...
        '     .records = radar_mode_%d_records, .recordCount = sizeof radar_mode_%d_records / sizeof radar_mode_%d_records[0]},\n'], ...
        id, c_string(names{k}), id, id, id, checksums(k), id, id, id);
end
fprintf(fid, ['};\n\nstatic const RadarCatalog cfg = {\n' ...
    '    .general = {sizeof radar_general / sizeof radar_general[0], radar_general, %.0fu},\n' ...
    '    .activeMode = %d, .activeName = %s,\n' ...
    '    .modeCount = sizeof radar_modes / sizeof radar_modes[0], .modes = radar_modes\n' ...
    '};\n\n#endif /* RADAR_CONFIG_H */\n'], generalChecksum, active, c_string(cfg.modes.name));
end

function s = collect_fields(fields)
s = struct();
for i = 1:size(fields, 1)
    keys = strsplit(fields{i, 1}, '.');
    s = setfield(s, keys{:}, fields{i, 2}); %#ok<SFLD>
end
end

function fields = flatten(s, prefix)
% Store scalar structures as dotted keys while keeping array and cell shapes.
fields = cell(0, 2);
names = fieldnames(s);
for k = 1:numel(names)
    name = names{k};
    path = [prefix name];
    value = s.(name);
    if isstruct(value) && isscalar(value) && ~isempty(fieldnames(value))
        fields = [fields; flatten(value, [path '.'])]; %#ok<AGROW>
    else
        fields(end+1, :) = {path, value}; %#ok<AGROW>
    end
end
end

function checksum = write_fields(fid, symbol, fields, root)
state = [1 0];
fprintf(fid, 'static const RadarCatalogField %s[] = {\n', symbol);
for k = 1:size(fields, 1)
    path = fields{k, 1};
    fprintf(fid, '    {%s, ', c_string(path));
    bytes = write_value(fid, fields{k, 2}, path, root);
    state = adler_update(state, [string_bytes(path), bytes]);
    fprintf(fid, '},\n');
end
fprintf(fid, '};\n\n');
checksum = state(1) + 65536 * state(2);
end

function bytes = write_value(fid, v, path, root)
if ndims(v) ~= 2, error('Cannot export cfg.%s: expected a scalar or two-dimensional value.', path); end
if ischar(v)
    if ~isempty(v) && ~isrow(v), error('Cannot export character matrix at cfg.%s.', path); end
    kind = 'RADAR_STRING';
    if strncmp(v, [root filesep], numel(root) + 1)
        kind = 'RADAR_PATH';
        v = strrep(v(numel(root)+2:end), filesep, '/');
    elseif ~isempty(v) && (strncmp(path, 'files.', 6) || ~isempty(regexp(path, '^io\..*Folder$', 'once'))) ...
            && isempty(regexp(v, '^(?:/|\\|[a-zA-Z]:)', 'once'))
        kind = 'RADAR_PATH';
    end
    bytes = [uint8(1 + strcmp(kind, 'RADAR_PATH')), string_bytes(v)];
    fprintf(fid, '{.kind = %s, .rows = 1, .cols = %d, .text = %s}', kind, numel(unicode2native(v, 'UTF-8')), c_string(v));
elseif isnumeric(v) || islogical(v)
    if ~isreal(v), error('Complex source setting cfg.%s cannot be represented.', path); end
    numbers = le_bytes(double(v(:)));
    if any(isnan(v(:)))
        octets = reshape(numbers, 8, []);
        octets(:, isnan(v(:))) = repmat(uint8([0 0 0 0 0 0 248 127]).', 1, nnz(isnan(v(:))));
        numbers = octets(:).';
    end
    bytes = [uint8(0), le_bytes(uint32(size(v))), numbers];
    fprintf(fid, '{.kind = RADAR_NUMBER, .rows = %d, .cols = %d, .numbers = ', size(v, 1), size(v, 2));
    write_numbers(fid, double(v(:)), '');
    fprintf(fid, '}');
elseif iscell(v) || (isstruct(v) && ~isscalar(v))
    items = cell(1, numel(v));
    fprintf(fid, '{.kind = RADAR_CELL, .rows = %d, .cols = %d', size(v, 1), size(v, 2));
    if ~isempty(v)
        fprintf(fid, ', .items = (const RadarCatalogValue[]){');
        for j = 1:numel(v)
            if j > 1, fprintf(fid, ', '); end
            if iscell(v), item = v{j}; else, item = v(j); end
            items{j} = write_value(fid, item, path, root);
        end
        fprintf(fid, '}');
    end
    fprintf(fid, '}');
    bytes = [uint8(3), le_bytes(uint32(size(v))), items{:}];
elseif isstruct(v)
    fields = flatten(v, '');
    members = cell(1, size(fields, 1));
    fprintf(fid, '{.kind = RADAR_STRUCT, .rows = 1, .cols = 1');
    if ~isempty(fields)
        fprintf(fid, ', .members = {%d, (const RadarCatalogField[]){', size(fields, 1));
        for k = 1:size(fields, 1)
            if k > 1, fprintf(fid, ', '); end
            fprintf(fid, '{%s, ', c_string(fields{k, 1}));
            payload = write_value(fid, fields{k, 2}, [path '.' fields{k, 1}], root);
            members{k} = [string_bytes(fields{k, 1}), payload];
            fprintf(fid, '}');
        end
        fprintf(fid, '}}');
    end
    fprintf(fid, '}');
    bytes = [uint8(4), members{:}, uint8(255)];
else
    error('Unsupported source setting cfg.%s of type %s.', path, class(v));
end
end

function write_records(fid, id, records)
fprintf(fid, 'static const RadarCatalogRecord radar_mode_%d_records[] = {\n', id);
for k = 1:numel(records)
    name = records{k}{1};
    value = records{k}{2};
    isComplex = strcmp(name, 'W') || ~isreal(value);
    data = double(value(:));
    if isComplex, data = [real(data).'; imag(data).']; end
    fprintf(fid, '    {%s, %d, %d, %d, ', c_string(name), isComplex, size(value, 1), size(value, 2));
    write_numbers(fid, data(:), name);
    fprintf(fid, '},\n');
end
fprintf(fid, '};\n\n');
end

function write_numbers(fid, data, name)
iq16 = strcmp(name, 'W');
if iq16
    if any(~isfinite(data)), error('DBF weights must be finite for IQ16 storage.'); end
    exponent = -15;
    peak = max([0; abs(data)]);
    if peak > 1
        [~, power] = log2(peak);
        exponent = max(exponent, power-16);
        while round(pow2(min(data), -exponent)) < -32768 || round(pow2(max(data), -exponent)) > 32767
            exponent = exponent + 1;
        end
    end
    codes = min(32767, round(pow2(data, -exponent)));
    if any(~isfinite(pow2(codes, exponent))), error('DBF weights exceed the IQ16 storage range.'); end
    format = 'RADAR_IQ16';
    type = 'RadarComplexI16';
else
    [format, type, codes, exponent] = lossless_codes(data);
    if strcmp(format, 'RADAR_F64') && any(strcmp(name, {'short_taps', 'long_taps'}))
        if any(~isfinite(data)), error('Nonfinite compression coefficient in %s.', name); end
        % Scale both components together. Work from binary mantissas so tiny
        % finite coefficients never require constructing 2^1074.
        format = 'RADAR_I64'; type = 'int64_t'; codes = zeros(size(data));
        nz = data ~= 0;
        if any(nz)
            [fraction, powers] = log2(data(nz));
            exponent = max(-1074, max(powers) - 63);
            codes(nz) = round(pow2(fraction, powers - exponent));
        end
    end
end
fprintf(fid, '{%s, %d, %d, ', format, exponent, numel(data));
if isempty(data), fprintf(fid, 'NULL}'); return; end
fprintf(fid, '(const %s[]){', type);
for first = 1:8:numel(codes)
    if first > 1, fprintf(fid, ',\n        '); end
    block = codes(first:min(first + 7, end));
    if iq16
        text = sprintf('{%.0f, %.0f}, ', block);
        text = text(1:end-2);
    elseif strcmp(format, 'RADAR_F64')
        text = c_numbers(block);
    else
        block(block == 0) = 0;          % An integer literal never needs a signed zero
        text = sprintf('%.0f, ', block);
        text = strrep(text(1:end-2), '-9223372036854775808', 'INT64_MIN');
    end
    fprintf(fid, '%s', text);
end
fprintf(fid, '}}');
end

function [format, type, codes, exponent] = lossless_codes(values)
% The least significant set bit of each binary64 mantissa determines the
% finest shared binary scale required for an exact integer representation.
format = 'RADAR_F64'; type = 'double'; codes = values; exponent = 0;
if any(~isfinite(values)) || any(1 ./ values(values == 0) == -Inf), return; end
nz = values ~= 0;
if any(nz)
    [fraction, powers] = log2(abs(values(nz)));
    mantissas = uint64(pow2(fraction, 53));
    bits = powers - 53;
    even = bitand(mantissas, uint64(1)) == 0;
    while any(even)
        mantissas(even) = bitshift(mantissas(even), -1);
        bits(even) = bits(even) + 1;
        even = bitand(mantissas, uint64(1)) == 0;
    end
    leastBit = min(bits);
    exponent = min(0, leastBit);
    % Scaling each mantissa separately also handles subnormal numbers.
    codes(nz) = sign(values(nz)) .* pow2(fraction, powers-exponent);
    if leastBit > 0 && any(codes < -2^63 | codes >= 2^63)
        exponent = leastBit;
        codes(nz) = sign(values(nz)) .* pow2(fraction, powers-exponent);
    end
    if any(codes < -2^63 | codes >= 2^63)
        codes = values;
        exponent = 0;
        return;
    end
end
if any(codes < -2^31 | codes >= 2^31)
    format = 'RADAR_I64'; type = 'int64_t';
elseif any(codes < -2^15 | codes >= 2^15)
    format = 'RADAR_I32'; type = 'int32_t';
else
    format = 'RADAR_I16'; type = 'int16_t';
end
end

function bytes = string_bytes(v)
bytes = [reshape(unicode2native(v, 'UTF-8'), 1, []), uint8(0)];
end

function bytes = le_bytes(values)
[~, ~, endian] = computer;
if endian == 'B', values = swapbytes(values); end
bytes = reshape(typecast(values(:), 'uint8'), 1, []);
end

function state = adler_update(state, bytes)
% Adler-32 of the canonical field encodings. Limit the block size so all
% intermediate sums are exact on implementations using IEEE doubles.
for first = 1:4096:numel(bytes)
    chunk = double(bytes(first:min(first+4095, end)));
    sums = state(1) + cumsum(chunk);
    state = mod([sums(end), state(2) + sum(sums)], 65521);
end
end

function text = c_string(value)
bytes = unicode2native(value, 'UTF-8');
if any(bytes == 0), error('C configuration strings cannot contain NUL.'); end
parts = cell(1, numel(bytes));
for i = 1:numel(bytes)
    byte = bytes(i);
    if byte == 34 || byte == 92 || byte == 63       % escape question marks to avoid C11 trigraphs
        parts{i} = [char(92), char(byte)];
    elseif byte < 32 || byte > 126
        parts{i} = sprintf('\\%03o', byte);
    else
        parts{i} = char(byte);
    end
end
text = ['"' parts{:} '"'];
end

function text = c_numbers(values)
text = sprintf('%.17g, ', values);
text = strrep(text, '-0,', '-0.0,');
text = regexprep(text, '(?i)-?nan', 'NAN');
text = regexprep(text, '(?i)inf', 'INFINITY');
text = text(1:end-2);
end
