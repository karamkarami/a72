function write_receiver_config_header(fid, records)
%WRITE_RECEIVER_CONFIG_HEADER  Emit the column-major receiver records as a C11 struct.
fprintf(fid, ['/* Generated receiver parameters. Arrays are column-major. ' ...
              'Complex values are consecutive real/imaginary pairs. */\n' ...
              '#ifndef RADAR_CONFIG_H\n#define RADAR_CONFIG_H\n\n#include <math.h>\n\ntypedef struct {\n']);
scalar = false(size(records));
for k = 1:numel(records)
    name = records{k}{1};
    value = records{k}{2};
    scalar(k) = isreal(value) && isscalar(value);
    if scalar(k)
        fprintf(fid, '    double %s;\n', name);
    else
        count = numel(value) * (1 + ~isreal(value));
        fprintf(fid, '    double %s[%d];\n', name, max(1, count));
    end
end
fprintf(fid, '} RadarConfigParameters;\n\nstatic const RadarConfigParameters cfg = {\n');
for k = 1:numel(records)
    value = records{k}{2};
    fprintf(fid, '    .%s = ', records{k}{1});
    if scalar(k)
        fprintf(fid, '%s,\n', c_numbers(double(value)));
    elseif isempty(value)
        fprintf(fid, '{0.0},\n');                 % C11 has no zero-length array members
    else
        complexValues = ~isreal(value);           % double() may discard an all-real complex flag
        data = double(value(:));
        if complexValues
            data = [real(data).'; imag(data).'];
        end
        fprintf(fid, '{\n');
        for first = 1:4:numel(data)
            last = min(first + 3, numel(data));
            fprintf(fid, '        %s', c_numbers(data(first:last)));
            if last < numel(data), fprintf(fid, ','); end
            fprintf(fid, '\n');
        end
        fprintf(fid, '    },\n');
    end
end
fprintf(fid, ['};\n\n/* S(name) and A(name, isComplex, rows, cols) describe the fields above. */\n' ...
              '#define RADAR_CONFIG_RECORDS(S,A)']);
for k = 1:numel(records)
    name = records{k}{1};
    value = records{k}{2};
    fprintf(fid, ' %s\n    ', '\');
    if scalar(k)
        fprintf(fid, 'S(%s)', name);
    else
        fprintf(fid, 'A(%s,%d,%d,%d)', name, ~isreal(value), size(value, 1), size(value, 2));
    end
end
fprintf(fid, '\n\n#endif /* RADAR_CONFIG_H */\n');
end

function text = c_numbers(values)
% Keep every finite double round-trippable and spell non-finite values as C constants.
text = sprintf('%.17g, ', values);
text = strrep(text, '-0,', '-0.0,');             % the C integer literal -0 loses the sign
text = regexprep(text, '(?i)-?nan', 'NAN');
text = regexprep(text, '(?i)inf', 'INFINITY');
text = text(1:end-2);
end
