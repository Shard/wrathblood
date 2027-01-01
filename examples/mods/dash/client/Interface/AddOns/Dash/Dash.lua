-- The names under Key Bindings. Bindings.xml has the binding itself.
BINDING_HEADER_DASH = "Dash"
BINDING_NAME_DASH = "Dash"

-- This code is only there in a wrathblood built with the mod.
function Dash_Press(down)
  if ModButton then ModButton("dash", 1, down) end
end

local frame = CreateFrame("Frame")
frame:RegisterEvent("MOD_CODE")
frame:SetScript("OnEvent", function(self, event, mod, text)
  if mod == "dash" then PlaySound("igMainMenuOptionCheckBoxOn") end
end)
