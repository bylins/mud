local ch = ctx.caster
local victim = ctx.cvict
if ch == nil or victim == nil then
  return
end

if not ch:isGod() and ch:hasAffect("kNoTeleport") then
  ctx:sendSpellMessage("kSummonFail", ch)
  return
end

local fnd_room = ctx:relocateTargetRoom(victim)
if fnd_room == nil then
  ctx:sendSpellMessage("kSummonFail", ch)
  return
end

if not ctx:enterRoomAllowed(ch, fnd_room) then
  return
end

ctx:spellAct("kCastDisappearToRoom", ch, nil, nil, true, false)
ctx:sendSpellMessage("kCustomMsgOne", ch)
ctx:moveCharacter(ch, fnd_room)
ctx:lookAtRoom(ch)
ctx:spellAct("kCastAppearToRoom", ch, nil, nil, true, false)
ctx:setBattleLag(ch, 2)
ctx:runGreetTriggers(ch)
