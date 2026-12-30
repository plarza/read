--[[--
aza Read for KOReader: the Read library on this device, and Read's records kept in step with it.

`readsync` (beside this file, from kindle/helper) does the work: aza sign-in, the account's records and files,
and CFI <-> XPointer. Several may be asked for at once: each waits for the one before. This side watches
KOReader. Before a sync it writes what changed here to `outbox.json`; after one it applies `library.json`:
places, highlights and bookmarks to the open book, places and finished marks to the others' settings, and
Read's shelves to KOReader's collections.

@module koplugin.azaread
--]]

local ConfirmBox = require("ui/widget/confirmbox")
local DataStorage = require("datastorage")
local Device = require("device")
local DocSettings = require("docsettings")
local Event = require("ui/event")
local InfoMessage = require("ui/widget/infomessage")
local NetworkMgr = require("ui/network/manager")
local Notification = require("ui/widget/notification")
local QRMessage = require("ui/widget/qrmessage")
local ReadCollection = require("readcollection")
local UIManager = require("ui/uimanager")
local WidgetContainer = require("ui/widget/container/widgetcontainer")
local ffiUtil = require("ffi/util")
local json = require("json")
local lfs = require("libs/libkoreader-lfs")
local logger = require("logger")
local _ = require("gettext")
local T = ffiUtil.template

local AzaRead = WidgetContainer:extend{
    name = "azaread",
    is_doc_only = false,
}

-- Paths --------------------------------------------------------------------

local STATE = DataStorage:getSettingsDir() .. "/azaread"
-- The key that opens the saved sign-in lives off the USB drive.
local KEYS = Device:isKindle() and "/var/local/azaread" or (DataStorage:getDataDir() .. "/azaread-keys")
local BOOKS = Device:isKindle() and "/mnt/us/books" or (DataStorage:getDataDir() .. "/books")
-- Every sync while the book is open and the Wi-Fi is up: ten minutes after the last page turn at most.
local IDLE_SYNC = 512

local function now_ms()
    return os.time() * 1000
end

local function read_json(path)
    local f = io.open(path, "r")
    if not f then return nil end
    local text = f:read("*a")
    f:close()
    -- null as nil, not a sentinel.
    local ok, value = pcall(json.decode, text, json.decode.simple)
    return ok and value or nil
end

local function write_json(path, value)
    local tmp = path .. ".tmp"
    local f = io.open(tmp, "w")
    if not f then return false end
    f:write(json.encode(value))
    f:close()
    return os.rename(tmp, path)
end

local function uuid()
    local f = io.open("/dev/urandom", "rb")
    local b = f and f:read(16) or tostring(os.time()) .. tostring(math.random())
    if f then f:close() end
    local hex = b:gsub(".", function(c) return string.format("%02x", c:byte()) end):sub(1, 32)
    hex = hex .. string.rep("0", 32 - #hex)
    local v = string.format("%x", 8 + (tonumber(hex:sub(17, 17), 16) % 4))
    return hex:sub(1, 8) .. "-" .. hex:sub(9, 12) .. "-4" .. hex:sub(14, 16) .. "-" .. v .. hex:sub(18, 20) .. "-" .. hex:sub(21, 32)
end

-- KOReader keeps times as local "YYYY-MM-DD HH:MM:SS".
local function parse_datetime(s)
    if type(s) ~= "string" then return nil end
    local y, mo, d, h, mi, se = s:match("^(%d+)-(%d+)-(%d+) (%d+):(%d+):(%d+)")
    if not y then return nil end
    return os.time{ year = tonumber(y), month = tonumber(mo), day = tonumber(d),
        hour = tonumber(h), min = tonumber(mi), sec = tonumber(se) } * 1000
end

local function format_datetime(ms)
    return os.date("%Y-%m-%d %H:%M:%S", math.floor((ms or now_ms()) / 1000))
end

local function realpath(p)
    return p and (ffiUtil.realpath(p) or p)
end

-- Plugin life ----------------------------------------------------------------

-- Starts KOReader once the Kindle has booted, in place of the Kindle's home screen, which leaving KOReader goes
-- back to. Once a boot, so leaving it really does leave.
local BOOT_JOB = "/etc/upstart/azaread-koreader.conf"
local BOOT_JOB_TEXT = [[
# aza Read: KOReader in place of the Kindle's home screen (koreader/plugins/azaread.koplugin).
start on started lab126_gui
task
script
  [ -e /tmp/azaread-koreader-started ] && exit 0
  touch /tmp/azaread-koreader-started
  sleep 8
  exec /mnt/us/koreader/koreader.sh --framework_stop
end script
]]

--- On a jailbroken Kindle: KOReader at boot, and no updates from Amazon (one would undo the jailbreak), as
-- renameotabin does it.
local function setUpKindle()
    if not Device:isKindle() or lfs.attributes("/etc/upstart", "mode") ~= "directory" then return end
    local f = io.open(BOOT_JOB, "r")
    local held = f and f:read("*a")
    if f then f:close() end
    local updates = lfs.attributes("/usr/bin/otaupd", "mode") or lfs.attributes("/usr/bin/otav3", "mode")
    if held == BOOT_JOB_TEXT and not updates then return end
    -- This boot came through KOReader already; the next one will too.
    local marker = io.open("/tmp/azaread-koreader-started", "w")
    if marker then marker:close() end
    os.execute("mntroot rw")
    if held ~= BOOT_JOB_TEXT then
        local out = io.open(BOOT_JOB, "w")
        if out then
            out:write(BOOT_JOB_TEXT)
            out:close()
        end
    end
    for _, name in ipairs({ "otaupd", "otav3" }) do
        if lfs.attributes("/usr/bin/" .. name, "mode") then
            os.rename("/usr/bin/" .. name, "/usr/bin/" .. name .. ".bck")
        end
    end
    os.execute("mntroot ro")
    logger.info("AzaRead: KOReader starts at boot, and Amazon's updates are off")
end

function AzaRead:init()
    lfs.mkdir(STATE)
    setUpKindle()
    self.ui.menu:registerToMainMenu(self)
    self.library = read_json(STATE .. "/library.json") or { books = {} }
    self:indexLibrary()
end

function AzaRead:indexLibrary()
    self.by_path = {}
    for id, book in pairs(self.library.books or {}) do
        self.by_path[realpath(book.path)] = id
    end
end

function AzaRead:binary()
    return self.path .. "/readsync"
end

--- Runs `readsync` without blocking the screen, and calls back with its JSON answer.
function AzaRead:run(args, callback)
    local out = STATE .. "/run-" .. args[1] .. ".json"
    os.remove(out)
    os.remove(out .. ".done")
    local quoted = {}
    for _, a in ipairs(args) do
        table.insert(quoted, "'" .. a:gsub("'", "'\\''") .. "'")
    end
    -- KOReader runs from its own folder, where data/ca-bundle.crt is.
    local cmd = string.format("(cd '%s' && SSL_CERT_FILE=data/ca-bundle.crt '%s' '%s' '%s' '%s' %s > '%s' 2>'%s.log'; touch '%s.done') &",
        lfs.currentdir(), self:binary(), STATE, KEYS, BOOKS, table.concat(quoted, " "), out, out, out)
    logger.dbg("AzaRead: running", cmd)
    os.execute(cmd)
    local started = os.time()
    local function poll()
        if lfs.attributes(out .. ".done", "mode") == "file" then
            local answer = read_json(out) or { error = "readsync stopped without answering" }
            os.remove(out .. ".done")
            callback(answer)
        elseif os.time() - started > 1024 then
            callback({ error = "readsync took too long" })
        else
            UIManager:scheduleIn(1, poll)
        end
    end
    UIManager:scheduleIn(1, poll)
end

function AzaRead:signedIn()
    return lfs.attributes(STATE .. "/client", "mode") == "file"
end

-- Menu ------------------------------------------------------------------------

function AzaRead:addToMainMenu(menu_items)
    menu_items.azaread = {
        text = _("aza Read"),
        sorting_hint = "tools",
        sub_item_table_func = function()
            if not self:signedIn() then
                return {
                    { text = _("Sign in with aza"), keep_menu_open = true, callback = function() self:signIn() end },
                }
            end
            local synced = self.library.synced
            return {
                {
                    text_func = function()
                        if self.syncing then return _("Syncing…") end
                        return synced and T(_("Sync now · last %1"), os.date("%H:%M", math.floor(synced / 1000))) or _("Sync now")
                    end,
                    keep_menu_open = true,
                    callback = function() self:sync(true) end,
                },
                {
                    text = _("Sign out"),
                    keep_menu_open = true,
                    callback = function()
                        UIManager:show(ConfirmBox:new{
                            text = _("Sign this Kindle out of aza Read?"),
                            ok_text = _("Sign out"),
                            ok_callback = function()
                                self:run({ "signout" }, function() UIManager:show(Notification:new{ text = _("Signed out") }) end)
                            end,
                        })
                    end,
                },
            }
        end,
    }
end

-- Signing in -------------------------------------------------------------------

function AzaRead:signIn()
    NetworkMgr:runWhenOnline(function()
        local wait = InfoMessage:new{ text = _("Asking aza…") }
        UIManager:show(wait)
        self:run({ "signin-start", "Kindle" }, function(answer)
            UIManager:close(wait)
            if not answer.qr then
                UIManager:show(InfoMessage:new{ text = answer.error or _("Couldn't start signing in") })
                return
            end
            local qr = QRMessage:new{
                text = answer.qr,
                width = Device.screen:getWidth(),
                height = Device.screen:getHeight(),
            }
            UIManager:show(qr)
            self:run({ "signin-wait" }, function(done)
                UIManager:close(qr)
                if done.identity then
                    UIManager:show(Notification:new{ text = _("Signed in") })
                    self:sync(true)
                else
                    UIManager:show(InfoMessage:new{ text = done.error or _("Not signed in") })
                end
            end)
        end)
    end)
end

-- Syncing ------------------------------------------------------------------------

--- Sends what changed here, fetches what changed elsewhere and every missing book, then applies it.
-- `interactive`: asked for, so it turns the Wi-Fi on and says how it went.
function AzaRead:sync(interactive)
    if self.syncing or not self:signedIn() then return end
    if not NetworkMgr:isOnline() then
        if not interactive then return end
        NetworkMgr:runWhenOnline(function() self:sync(true) end)
        return
    end
    self.syncing = true
    self:collect()
    self:run({ "sync" }, function(answer)
        self.syncing = false
        if answer.error then
            logger.warn("AzaRead: sync failed:", answer.error)
            if interactive or answer.signedOut then
                UIManager:show(InfoMessage:new{ text = answer.signedOut and _("Signed out of aza Read") or answer.error })
            end
            return
        end
        self.library = read_json(STATE .. "/library.json") or self.library
        self:indexLibrary()
        self:applyAll()
        if interactive then
            local text = answer.downloaded and answer.downloaded > 0
                and T(_("Synced · %1 books fetched"), answer.downloaded) or _("Synced")
            UIManager:show(Notification:new{ text = text })
        end
        if answer.downloaded and answer.downloaded > 0 and self.ui.file_chooser then
            self.ui.file_chooser:refreshPath()
        end
    end)
end

--- Everything that changed on the Kindle since the last sync, into `outbox.json`.
function AzaRead:collect()
    local outbox = read_json(STATE .. "/outbox.json") or {}
    outbox.books = outbox.books or {}
    local function entry(id)
        outbox.books[id] = outbox.books[id] or {}
        return outbox.books[id]
    end
    if self.ui.document then
        self:collectOpen(entry)
    end
    ReadCollection:_read()
    local open = self.ui.document and realpath(self.ui.document.file)
    local snapshot = self:shelfSnapshot()
    for id, book in pairs(self.library.books or {}) do
        local path = realpath(book.path)
        -- The finished mark, set from the file browser or the end of a book.
        if path ~= open and lfs.attributes(path, "mode") == "file" and DocSettings:hasSidecarFile(path) then
            local ds = DocSettings:open(path)
            local state = ds:readSetting("azaread") or {}
            local summary = ds:readSetting("summary") or {}
            local finished = summary.status == "complete"
            if state.finished ~= nil and state.finished ~= finished then
                entry(id).finished = { value = finished, time = now_ms() }
                state.finished = finished
                ds:saveSetting("azaread", state)
                ds:flush()
            end
        end
        -- Collections this book was put in or taken out of.
        local was = snapshot[id] or {}
        local shelves = {}
        local any = false
        for name, coll in pairs(ReadCollection.coll or {}) do
            local now_in = coll[path] ~= nil
            if now_in ~= (was[name] or false) and (now_in or was[name] ~= nil) then
                shelves[name] = { value = now_in, time = now_ms() }
                any = true
            end
        end
        for name, on in pairs(was) do
            if on and not (ReadCollection.coll or {})[name] then
                shelves[name] = { value = false, time = now_ms() }
                any = true
            end
        end
        if any then entry(id).shelves = shelves end
    end
    for id, e in pairs(outbox.books) do
        if next(e) == nil then outbox.books[id] = nil end
    end
    if next(outbox.books) then
        write_json(STATE .. "/outbox.json", outbox)
    end
end

--- The open book's place, highlights, bookmarks and finished mark.
function AzaRead:collectOpen(entry)
    local id = self.by_path[realpath(self.ui.document.file)]
    if not id or (self.ui.rolling and self.ui.rolling.using_non_normalized_xpointers) then return end
    local ds = self.ui.doc_settings
    local state = ds:readSetting("azaread") or { known = {} }
    state.known = state.known or {}
    local e = entry(id)
    local doc = self.ui.document
    local count = doc:getPageCount()
    local function progress_of(page)
        return count > 0 and math.max(0, math.min(1, (page - 1) / math.max(1, count - 1))) or 0
    end
    -- The place, if a page was turned since the last sync.
    if state.place_turned and state.place_turned > (state.place_sent or 0) then
        local percent = self.view and self.view.footer and self.view.footer.percent_finished
        if self.ui.rolling then
            local xp = doc:getXPointer()
            e.place = { xp = xp, progress = percent or progress_of(doc:getPageFromXPointer(xp)), time = state.place_turned }
        elseif self.ui.paging then
            local page = self.ui.paging.current_page
            e.place = { page = page, progress = percent or progress_of(page), time = state.place_turned }
        end
        state.place_sent = state.place_turned
    end
    -- The finished mark.
    local summary = ds:readSetting("summary") or {}
    local finished = summary.status == "complete"
    if state.finished ~= nil and state.finished ~= finished then
        e.finished = { value = finished, time = now_ms() }
    end
    state.finished = finished
    -- Highlights and bookmarks: each one new or changed since the last sync, each one gone, and each one that
    -- was sent and isn't in the library all the same.
    local seen, held = {}, {}
    for _, list in ipairs({ "highlights", "bookmarks" }) do
        for _, r in ipairs(self.library.books[id][list] or {}) do held[r.id] = true end
    end
    e.highlights = e.highlights or {}
    e.bookmarks = e.bookmarks or {}
    for _, item in ipairs(self.ui.annotation.annotations or {}) do
        item.aza_id = item.aza_id or uuid()
        seen[item.aza_id] = true
        local sig = table.concat({ tostring(item.page), tostring(item.pos0), tostring(item.pos1),
            tostring(item.color), tostring(item.drawer), tostring(item.datetime_updated or item.datetime) }, "|")
        local known = state.known[item.aza_id]
        local again = known and known.sig == sig
        if not again or not held[item.aza_id] then
            local changed = parse_datetime(item.datetime_updated or item.datetime) or now_ms()
            if again then
                changed = known.changed
            elseif known and changed <= (known.changed or 0) then
                changed = now_ms()
            end
            local made = parse_datetime(item.datetime) or changed
            local page = self.ui.rolling and doc:getPageFromXPointer(item.page) or item.page
            if item.drawer then
                if self.ui.rolling and type(item.pos0) == "string" then
                    table.insert(e.highlights, { id = item.aza_id, pos0 = item.pos0, pos1 = item.pos1,
                        text = item.text or "", color = item.color or "yellow", progress = progress_of(page),
                        made = made, changed = changed, removed = false })
                end
            else
                local b = { id = item.aza_id, text = item.text or "", progress = progress_of(page),
                    made = made, changed = changed, removed = false }
                if self.ui.rolling then b.xp = item.page else b.page = item.page end
                table.insert(e.bookmarks, b)
            end
            state.known[item.aza_id] = { sig = sig, changed = changed, bookmark = not item.drawer }
        end
    end
    for aza_id, known in pairs(state.known) do
        if not seen[aza_id] and not known.removed then
            local gone = { id = aza_id, text = "", progress = 0, made = known.changed or now_ms(),
                changed = now_ms(), removed = true, color = "yellow" }
            table.insert(known.bookmark and e.bookmarks or e.highlights, gone)
            known.removed = true
            known.changed = gone.changed
        end
    end
    if #e.highlights == 0 then e.highlights = nil end
    if #e.bookmarks == 0 then e.bookmarks = nil end
    ds:saveSetting("azaread", state)
end

-- Collections as last synced: book ID -> { name = true/false }.
function AzaRead:shelfSnapshot()
    local s = read_json(STATE .. "/shelves-seen.json") or {}
    return s
end

--- What the last sync brought: to the open book, to the others' settings, and to the collections.
function AzaRead:applyAll()
    local open = self.ui.document and realpath(self.ui.document.file)
    for id, book in pairs(self.library.books or {}) do
        local path = realpath(book.path)
        if path == open then
            self:applyOpen(id, book, true)
        elseif lfs.attributes(path, "mode") == "file" then
            self:applyClosed(book, path)
        end
    end
    self:applyShelves()
end

--- A book not open: where to open it, how far through it is, and whether it's finished.
function AzaRead:applyClosed(book, path)
    local ds = DocSettings:open(path)
    local state = ds:readSetting("azaread") or { known = {} }
    local changed = false
    local place = book.place
    if place and place.time > math.max(state.place_applied or 0, state.place_turned or 0) then
        if book.format == "pdf" and place.page then
            ds:saveSetting("last_page", place.page)
        elseif place.xp then
            if ds:hasNot("cre_dom_version") then
                -- A book never opened here: crengine's newest tree, which Read's places are converted for.
                ds:saveSetting("cre_dom_version", require("document/credocument"):engineInit().getLatestDomVersion())
            end
            ds:saveSetting("last_xpointer", place.xp)
        end
        ds:saveSetting("percent_finished", place.progress)
        state.place_applied = place.time
        changed = true
    end
    local finished = book.finished
    if finished and finished.time > (state.finished_applied or 0) then
        local summary = ds:readSetting("summary") or {}
        local is = summary.status == "complete"
        if is ~= finished.value then
            summary.status = finished.value and "complete" or "reading"
            summary.modified = os.date("%Y-%m-%d")
            ds:saveSetting("summary", summary)
        end
        state.finished = finished.value
        state.finished_applied = finished.time
        changed = true
    end
    if changed then
        ds:saveSetting("azaread", state)
        ds:flush()
    end
end

--- The open book: other devices' highlights and bookmarks, its finished mark, and a newer place.
-- `asking`: the book's already being read, so a jump is offered rather than made.
function AzaRead:applyOpen(id, book, asking)
    if self.ui.rolling and self.ui.rolling.using_non_normalized_xpointers then return end
    local ds = self.ui.doc_settings
    local doc = self.ui.document
    local state = ds:readSetting("azaread") or { known = {} }
    state.known = state.known or {}
    local annotations = self.ui.annotation.annotations
    local by_id = {}
    for i, item in ipairs(annotations) do
        if item.aza_id then by_id[item.aza_id] = i end
    end
    local modified = false
    local function apply(list, is_highlight)
        for _, r in ipairs(list or {}) do
            local known = state.known[r.id]
            local newer = not known or (r.changed or 0) > (known.changed or 0)
            local index = by_id[r.id]
            if newer then
                if r.removed then
                    if index then
                        table.remove(annotations, index)
                        modified = true
                        by_id = {}
                        for i, item in ipairs(annotations) do
                            if item.aza_id then by_id[item.aza_id] = i end
                        end
                    end
                    state.known[r.id] = { changed = r.changed, removed = true, bookmark = not is_highlight }
                else
                    local pos = is_highlight and r.pos0 or (self.ui.rolling and r.xp or r.page)
                    local valid = pos ~= nil
                    if valid and self.ui.rolling then
                        valid = doc:isXPointerInDocument(pos) and (not is_highlight or doc:isXPointerInDocument(r.pos1))
                    end
                    if valid then
                        if index then table.remove(annotations, index) end
                        local item = {
                            page = pos,
                            text = r.text ~= "" and r.text or nil,
                            datetime = format_datetime(r.made),
                            datetime_updated = format_datetime(r.changed),
                            aza_id = r.id,
                        }
                        if is_highlight then
                            item.pos0 = r.pos0
                            item.pos1 = r.pos1
                            item.drawer = (self.view and self.view.highlight and self.view.highlight.saved_drawer) or "lighten"
                            item.color = r.color
                            item.text = r.text
                        end
                        item.chapter = self.ui.toc:getTocTitleByPage(pos)
                        if item.chapter == "" then item.chapter = nil end
                        self.ui.annotation:addItem(item)
                        modified = true
                        by_id = {}
                        for i, it in ipairs(annotations) do
                            if it.aza_id then by_id[it.aza_id] = i end
                        end
                        local sig = table.concat({ tostring(item.page), tostring(item.pos0), tostring(item.pos1),
                            tostring(item.color), tostring(item.drawer), tostring(item.datetime_updated or item.datetime) }, "|")
                        state.known[r.id] = { sig = sig, changed = r.changed, bookmark = not is_highlight }
                    end
                end
            end
        end
    end
    if self.ui.rolling then apply(book.highlights, true) end
    apply(book.bookmarks, false)
    if modified then
        self.ui:handleEvent(Event:new("AnnotationsModified", { annotations[1] or {} }))
        UIManager:setDirty(self.view.dialog, "ui")
    end
    -- The finished mark.
    local finished = book.finished
    if finished and finished.time > (state.finished_applied or 0) then
        local summary = ds:readSetting("summary") or {}
        if (summary.status == "complete") ~= finished.value then
            summary.status = finished.value and "complete" or "reading"
            summary.modified = os.date("%Y-%m-%d")
            ds:saveSetting("summary", summary)
        end
        state.finished = finished.value
        state.finished_applied = finished.time
    end
    -- The place, when another device read on since this one last moved.
    local place = book.place
    if place and place.time > math.max(state.place_applied or 0, state.place_turned or 0) then
        state.place_applied = place.time
        local go = function()
            if self.ui.rolling and place.xp and doc:isXPointerInDocument(place.xp) then
                self.ui:handleEvent(Event:new("GotoXPointer", place.xp))
            elseif self.ui.paging and place.page then
                self.ui:handleEvent(Event:new("GotoPage", place.page))
            end
        end
        if asking then
            local page = self.ui.rolling and place.xp and doc:getPageFromXPointer(place.xp) or place.page
            UIManager:show(ConfirmBox:new{
                text = T(_("Go to page %1, where you were on another device?"), page or "?"),
                ok_text = _("Go"),
                ok_callback = go,
            })
        else
            go()
        end
    end
    ds:saveSetting("azaread", state)
end

--- Read's shelves as collections: each book in exactly the ones it's on.
function AzaRead:applyShelves()
    ReadCollection:_read()
    local seen = {}
    local updated = {}
    for id, book in pairs(self.library.books or {}) do
        local path = realpath(book.path)
        seen[id] = {}
        if lfs.attributes(path, "mode") == "file" then
            for name, s in pairs(book.shelves or {}) do
                if s.value then
                    if not ReadCollection.coll[name] then
                        ReadCollection:addCollection(name)
                    end
                    if not ReadCollection.coll[name][path] then
                        ReadCollection:addItem(path, name)
                        updated[name] = true
                    end
                elseif ReadCollection.coll[name] and ReadCollection.coll[name][path] then
                    ReadCollection.coll[name][path] = nil
                    updated[name] = true
                end
            end
            for name, coll in pairs(ReadCollection.coll) do
                seen[id][name] = coll[path] ~= nil
            end
        end
    end
    if next(updated) then
        ReadCollection:write(updated)
    end
    write_json(STATE .. "/shelves-seen.json", seen)
end

-- Reading events ----------------------------------------------------------------

function AzaRead:onReaderReady()
    local id = self.by_path[realpath(self.ui.document.file)]
    if not id then return end
    self.book_id = id
    self:applyOpen(id, self.library.books[id], false)
    -- Then fetch what the other devices did since the last sync, in the background.
    UIManager:scheduleIn(2, function() self:sync(false) end)
end

function AzaRead:onPageUpdate()
    if not self.book_id then return end
    local state = self.ui.doc_settings:readSetting("azaread") or { known = {} }
    state.place_turned = now_ms()
    self.ui.doc_settings:saveSetting("azaread", state)
    -- Sent a while after reading stops, so it isn't a sync a page.
    UIManager:unschedule(self.idleSync)
    self.idleSync = self.idleSync or function() self:sync(false) end
    UIManager:scheduleIn(IDLE_SYNC, self.idleSync)
end

function AzaRead:onCloseDocument()
    if not self.book_id then return end
    UIManager:unschedule(self.idleSync)
    self:collect()
    self.book_id = nil
    -- The sync itself runs once the reader has gone, from the file browser's copy of this plugin.
    UIManager:scheduleIn(1, function()
        local FileManager = require("apps/filemanager/filemanager")
        if FileManager.instance and FileManager.instance.azaread then
            FileManager.instance.azaread:sync(false)
        end
    end)
end

function AzaRead:onSuspend()
    if self.ui.document and self.book_id then
        self:collect()
    end
end

function AzaRead:onResume()
    UIManager:scheduleIn(4, function() self:sync(false) end)
end

function AzaRead:onNetworkConnected()
    UIManager:scheduleIn(2, function() self:sync(false) end)
end

return AzaRead
