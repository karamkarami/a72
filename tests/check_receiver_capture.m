function [ok, nPri] = check_receiver_capture(logText, nExpected, plotsFile, tracksFile)
%CHECK_RECEIVER_CAPTURE  Verify the complete input count and header-only receiver reports.
tok = regexp(logText, 'PRIs processed: (\d+)', 'tokens', 'once');
nPri = NaN;
if ~isempty(tok), nPri = str2double(tok{1}); end
ok = nExpected > 0 && nPri == nExpected && ...
     ~isempty(regexp(logText, 'incomplete PRIs 0(\s|$)', 'once'));
ok = header_only(plotsFile, 'time_s,az_deg,range_m,') && ...
     header_only(tracksFile, 'id,confirmed,deleted,') && ok;
fprintf('Capture: %g of %d PRIs; empty plot and track reports: %d\n', nPri, nExpected, ok);
end

function ok = header_only(file, prefix)
ok = false;
if exist(file, 'file') ~= 2, return; end
text = strtrim(fileread(file));
ok = strncmp(text, prefix, numel(prefix)) && isempty(regexp(text, '[\r\n]', 'once'));
end
