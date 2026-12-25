-- Every word crengine sees in a book, with its XPointer: `luajit crengine-words.lua <epub> <most words>`, run from a KOReader folder.
require("setupkoenv")
local cre = require("libs/libkoreader-cre")
cre.initCache("/tmp/cr3cache", 0, true, 40)
cre.initHyphDict("./data/hyph/")
for _, f in ipairs({"./fonts/noto/NotoSans-Regular.ttf"}) do pcall(cre.registerFont, f) end
local doc = cre.newDocView(600, 800, 1)
doc:setIntProperty("crengine.render.requested_dom_version", cre.getLatestDomVersion())
doc:setStyleSheet("./data/epub.css", "")
assert(doc:loadDocument(arg[1]), "load failed")
doc:renderDocument()
local max = tonumber(arg[2] or "200000")
local xp = doc:getNextVisibleWordStart("/body/DocFragment[1]")
local n = 0
local seen = {}
while xp and n < max do
  if seen[xp] then break end
  seen[xp] = true
  local e = doc:getNextVisibleWordEnd(xp)
  local t = e and doc:getTextFromXPointers(xp, e) or ""
  io.write(xp, "\t", (t:gsub("[\t\n]", " ")), "\n")
  n = n + 1
  xp = doc:getNextVisibleWordStart(xp)
end
