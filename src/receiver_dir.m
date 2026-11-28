function d = receiver_dir()
%RECEIVER_DIR  Folder of the Linux C receiver (CLion/CMake project).
root = fileparts(fileparts(mfilename('fullpath')));
d = fullfile(root, 'radar_receiver_linux');
end
