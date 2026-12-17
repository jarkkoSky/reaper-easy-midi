-- Reads ExtState lines "key<TAB>value" on stdin, runs one bridge cycle, prints the new state and inserted notes.
package.path = 'tests/?.lua;' .. package.path
local M = require('mock_reaper')
local Bridge = dofile('reaper/Easy Midi.lua')
for line in io.lines() do
  local k, v = line:match('^([^\t]+)\t(.*)$')
  if k then M.state[k] = v end
end
M.cursor = 0
Bridge.handle()
for k, v in pairs(M.state) do print('state', k, v) end
for _, item in ipairs(M.items) do
  for _, n in ipairs(item.take.notes) do print('note', n.s, n.e, n.chan, n.pitch, n.vel) end
end
