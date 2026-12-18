-- Runs the bridge on the mock REAPER API for tests/mock_reaper_server.py, keeping its state
-- (the linked item) between requests. Each request on stdin: "key<TAB>value" lines, then "END".
-- Each answer: "state<TAB>key<TAB>value" and "item<TAB>index<TAB>s e chan pitch vel ..." lines, then "DONE".
package.path = 'tests/?.lua;' .. package.path
local M = require('mock_reaper')
local Bridge = dofile('reaper/Easy Midi.lua')
while true do
  local line = io.read('l')
  if not line then break end
  if line == 'END' then
    Bridge.handle()
    -- Values escaped as REAPER's web interface does, so an answer can hold line breaks.
    for k, v in pairs(M.state) do io.write('state\t', k, '\t', (v:gsub('\\', '\\\\'):gsub('\n', '\\n'):gsub('\t', '\\t')), '\n') end
    for i, item in ipairs(M.items) do
      local notes = {}
      for _, n in ipairs(item.take.notes) do notes[#notes + 1] = table.concat({n.s, n.e, n.chan, n.pitch, n.vel}, ' ') end
      io.write('item\t', i, '\t', table.concat(notes, ' '), '\n')
    end
    io.write('DONE\n')
    io.flush()
  else
    local k, v = line:match('^([^\t]+)\t(.*)$')
    if k then M.state[k] = v end
  end
end
