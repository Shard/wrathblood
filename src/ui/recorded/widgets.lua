-- Numbers every widget, frames first, and says all about each that its place hangs on. For ask.py.
IDS, ALL = {}, {}
do
  local f = EnumerateFrames()
  while f do
    ALL[#ALL+1] = f IDS[f] = #ALL
    f = EnumerateFrames(f)
  end
  local n = #ALL
  for i = 1, n do
    for _, g in ipairs({ALL[i]:GetRegions()}) do ALL[#ALL+1] = g IDS[g] = #ALL end
  end
end
local function N(v) if v == nil then return '-' elseif type(v) == 'number' then return format('%.9g', v) else return tostring(v) end end
local function E(s) return (s:gsub('[\\\n\t\r]', {['\\']='\\\\', ['\n']='\\n', ['\t']='\\t', ['\r']='\\r'})) end
function LINE(i)
  local o = ALL[i]
  local t = o:GetObjectType()
  local fr = o.GetFrameLevel ~= nil
  local p = {fr and 'F' or 'R', i, t, IDS[o:GetParent() or 0] or 0, o:IsShown() and 1 or 0, o:IsVisible() and 1 or 0, E(o:GetName() or '')}
  if fr then
    p[#p+1] = N(o:GetScale()) p[#p+1] = N(o:GetEffectiveScale()) p[#p+1] = o:IsClampedToScreen() and 1 or 0
    p[#p+1] = o:GetFrameStrata() p[#p+1] = o:GetFrameLevel()
    local c = t == 'ScrollFrame' and o:GetScrollChild()
    p[#p+1] = c and (IDS[c] or '?') or 0
    p[#p+1] = c and N(o:GetHorizontalScroll()) or 0 p[#p+1] = c and N(o:GetVerticalScroll()) or 0
    p[#p+1] = c and N(o:GetHorizontalScrollRange()) or 0 p[#p+1] = c and N(o:GetVerticalScrollRange()) or 0
  elseif t == 'FontString' then
    local a, b, c = o:GetFont()
    p[#p+1] = N(o:GetStringWidth()) p[#p+1] = N(o:GetStringHeight())
    p[#p+1] = E(a or '') p[#p+1] = N(b) p[#p+1] = c or '' p[#p+1] = o:CanWordWrap() and 1 or 0 p[#p+1] = E(o:GetText() or '')
  end
  local k = o:GetNumPoints()
  p[#p+1] = k
  for j = 1, k do
    local a, r, q, x, y = o:GetPoint(j)
    p[#p+1] = a p[#p+1] = r and (IDS[r] or '?') or 0 p[#p+1] = q p[#p+1] = N(x) p[#p+1] = N(y)
  end
  p[#p+1] = '=' p[#p+1] = N(o:GetLeft()) p[#p+1] = N(o:GetBottom()) p[#p+1] = N(o:GetRight()) p[#p+1] = N(o:GetTop())
  p[#p+1] = N(o:GetWidth()) p[#p+1] = N(o:GetHeight())
  return table.concat(p, '\t')
end
function LINES(a, b) local t = {} for i = a, min(b, #ALL) do t[#t+1] = LINE(i) end return table.concat(t, '\n') end
-- The size each was given: what GetWidth says without anchors and without a text. 1 stands for a font
-- string without one.
function GIVEN(a, b)
  local t = {}
  for i = a, min(b, #ALL) do
    local o = ALL[i]
    local pts = {}
    for j = 1, o:GetNumPoints() do pts[j] = {o:GetPoint(j)} end
    local s = o:GetObjectType() == 'FontString' and o:GetText()
    local fr = o.GetFrameLevel ~= nil
    if fr then o:ClearAllPoints() end
    if s then o:SetText('') end
    t[#t+1] = N(o:GetWidth()) .. '\t' .. N(o:GetHeight())
    if s then o:SetText(s) end
    if fr then for _, q in ipairs(pts) do o:SetPoint(q[1], q[2], q[3], q[4], q[5]) end end
  end
  return table.concat(t, '\n')
end
return #ALL
