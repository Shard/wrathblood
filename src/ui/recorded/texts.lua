-- Sizes of texts: all that the interface has in its globals, and some odd ones, in the four fonts, any
-- size, ring, scale and width. For ask.py.
STR = {}
for k, v in pairs(_G) do if type(k) == 'string' and type(v) == 'string' and k:match('^[A-Z][A-Z0-9_]+$') and #v > 0 and #v < 3000 then STR[#STR+1] = {k, v} end end
table.sort(STR, function(a, b) return a[1] < b[1] end)
for i = 1, #STR do STR[i] = STR[i][2] end
for _, s in ipairs({'  leading spaces', 'trailing spaces   ', 'two  spaces', 'a\nb', 'a\n', '\n', '\n\n', 'a|nb|n|nc', '|cffff0000red|r plain', '|cff12', '||', 'a||b', '|Hitem:2589:0|h[Linen Cloth]|h', 'x |Hitem:1|h[A B C D E F G H I J]|h y', '|H|hx|h', 'caf\195\169 \195\132\195\150\195\156 \195\159', '\208\159\209\128\208\184\208\178\208\181\209\130', '\228\189\160\229\165\189', 'tab\there', '1 |4point:points; 2 |4point:points;', '|4a:b', '\194\160nb\194\160sp', 'supercalifragilisticexpialidocious', '\226\128\148 dash \226\128\162 bullet', '|r|r|r', '   ', 'a|', '|', '|x', '100%', '\255\254'}) do STR[#STR+1] = s end
FH = CreateFrame('Frame', nil, UIParent) FH:SetPoint('CENTER') FH:SetWidth(10) FH:SetHeight(10)
FS = FH:CreateFontString(nil, 'ARTWORK') FS:SetPoint('CENTER')
local faces = {'Fonts\\FRIZQT__.TTF', 'Fonts\\ARIALN.TTF', 'Fonts\\MORPHEUS.TTF', 'Fonts\\skurri.TTF'}
local flags = {'', 'OUTLINE', 'THICKOUTLINE', ''}
local scales = {1, 0.8, 1.3, 1}
local function E(s) return (s:gsub('[\\\n\t\r]', {['\\']='\\\\', ['\n']='\\n', ['\t']='\\t', ['\r']='\\r'})) end
local seed = 12345
local function rnd(n) seed = (seed * 16807) % 2147483647 return seed % n + 1 end
function ASK(a, b)
  local t = {}
  for i = a, b do
    local s = STR[(i * 7) % #STR + 1]
    if i > 5500 then s = STR[#STR - (i % 31)] end
    seed = i * 7919 + 1 rnd(2)
    local face, h, fl, sc = faces[rnd(4)], ({8, 9, 10, 11, 12, 12, 13, 14, 15, 16, 18, 20, 24, 26, 32, 40})[rnd(16)], flags[rnd(4)], scales[rnd(4)]
    local w = rnd(2) == 1 and 0 or rnd(400)
    FH:SetScale(sc) FS:SetFont(face, h, fl) FS:SetWidth(w) FS:SetText(s)
    t[#t+1] = table.concat({face, h, fl, sc, w, E(s), E(FS:GetText() or ''), format('%.9g', FS:GetStringWidth()), format('%.9g', FS:GetStringHeight()), format('%.9g', FS:GetHeight()), format('%.9g', FS:GetWidth())}, '\t')
  end
  return table.concat(t, '\n')
end
return #STR
