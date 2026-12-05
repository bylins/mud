-- Room-affect handler for kThunderstorm. tickDuration counts down 7 to 0. Not a spell cast
-- (ctx.spellId is kUndefined), so messages go through sendRoomAffectMessage, not sendSpellMessage.
return function(ctx)
  if ctx.caster == nil then
    return true
  end

  local tick = ctx.tickDuration
  local level = ctx.caster:level()

  if tick == 7 then
    if not ctx:castSelfSpell("kControlWeather", level) then
      ctx.tickDuration = 0
      return "break"
    end
    ctx:setSky(1) -- kSkyCloudy
    ctx:sendRoomAffectMessage("kThunderstorm", "kCustomMsgOne")
  elseif tick == 6 then
    ctx:sendRoomAffectMessage("kThunderstorm", "kCustomMsgTwo")
    ctx:castAreaInRoom("kDeafness", level)
  elseif tick == 5 then
    ctx:sendRoomAffectMessage("kThunderstorm", "kCustomMsgThree")
    ctx:castAreaInRoom("kColdWind", level)
  elseif tick == 4 then
    ctx:sendRoomAffectMessage("kThunderstorm", "kCustomMsgFour")
    ctx:castAreaInRoom("kAcid", level)
  elseif tick == 3 then
    ctx:sendRoomAffectMessage("kThunderstorm", "kCustomMsgFive")
    ctx:castAreaInRoom("kLightingBolt", level)
  elseif tick == 2 then
    ctx:sendRoomAffectMessage("kThunderstorm", "kCustomMsgSix")
    ctx:castAreaInRoom("kCallLighting", level)
  elseif tick == 1 then
    ctx:sendRoomAffectMessage("kThunderstorm", "kCustomMsgSeven")
    ctx:castAreaInRoom("kWhirlwind", level)
  else
    ctx:setSky(0) -- kSkyCloudless
    ctx:sendRoomAffectMessage("kThunderstorm", "kCustomMsgEight")
  end

  return true
end
