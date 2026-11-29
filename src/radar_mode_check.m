function m = radar_mode_check(cfg)
%RADAR_MODE_CHECK  Check cfg.modes (radar_config.m, apply_radar_mode.m): at most 8 modes, numbers 0 ... 7, the
% active one among them. Without cfg.modes (older configurations): mode 0.
m = struct('available', 0, 'active', 0, 'name', '');
if ~isfield(cfg, 'modes'), return; end
md = cfg.modes;
if isfield(md, 'available'), m.available = md.available; end
if isfield(md, 'active'), m.active = md.active; end
if isfield(md, 'name'), m.name = md.name; end
if isfield(md, 'subMode') || (isfield(cfg, 'wave') && isfield(cfg.wave, 'singlePulse'))
    error(['cfg.modes.subMode and cfg.wave.singlePulse no longer exist: a mode with one sub-pulse ' ...
           'per PRI switches the other one off (cfg.wave.<pulse>.enable = false in its mode file).']);
end
a = m.available;
if isempty(a) || ~isnumeric(a) || numel(a) > 8 || any(a(:) ~= round(a(:))) || any(a(:) < 0 | a(:) > 7) || ...
        numel(unique(a)) ~= numel(a)
    error('cfg.modes.available must hold 1 to 8 different mode numbers 0 ... 7.');
end
if ~isscalar(m.active) || ~any(a(:) == m.active)
    error('cfg.modes.active = %s is not one of cfg.modes.available = [%s].', mat2str(m.active), num2str(a(:).'));
end
end
