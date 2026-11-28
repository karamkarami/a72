function p = dbf_matrix_parameters(cfg)
%DBF_MATRIX_PARAMETERS  Parameters that identify a generated DBF matrix.
nBeams = 20;
if isfield(cfg.ant, 'nBeams') && ~isempty(cfg.ant.nBeams)
    nBeams = cfg.ant.nBeams;
end
if ~isnumeric(nBeams) || ~isreal(nBeams) || ~isscalar(nBeams) || ~isfinite(nBeams) || ...
        nBeams < 1 || nBeams ~= fix(nBeams) || nBeams > double(intmax('int32')) / cfg.ant.nElements
    error('cfg.ant.nBeams must be a positive whole number that fits the DBF matrix.');
end
p = struct('fc', cfg.fc, 'nElements', cfg.ant.nElements, 'nBeams', nBeams, ...
           'tilt_deg', cfg.ant.tilt_deg, 'spacing', cfg.ant.elementSpacing_lambda);
end
