local ch = ctx.caster
local victim = ctx.cvict
if ch == nil then
  return
end

if victim == nil or victim.isNpc or ch.roomVnum ~= victim.roomVnum or ctx:isAtLeastImmortalLevel(victim) then
  ctx:sendSpellMessage("kSummonFail", ch)
  return
end

if not ch:isGod() and victim:hasAffect("kNoTeleport") then
  ctx:sendSpellMessage("kSummonFail", ch)
  return
end

if victim.uid ~= ch.uid then
  if ctx:sameGroup(ch, victim) then
    if ctx:roll(1, 100) <= 5 then
      ctx:sendSpellMessage("kSummonFail", ch)
      return
    end
  elseif not ctx:isAutonomousNpc(ch) then
    ctx:sendSpellMessage("kSummonFail", ch)
    return
  end

  if (ch.isNpc and ctx:saving(victim, "kWill", ch:intellect())) or victim:isGod() then
    return
  end
end

local to_room = ctx:recallLoadRoom(victim)
if to_room == nil then
  ctx:sendSpellMessage("kSummonFail", ch)
  return
end

local fnd_room = ctx:randomZoneRoom(victim, to_room)
if fnd_room == nil then
  to_room = ctx:closeRentRoom(to_room)
  fnd_room = to_room and ctx:randomZoneRoom(victim, to_room) or nil
end
if fnd_room == nil then
  ctx:sendSpellMessage("kSummonFail", ch)
  return
end

if not ctx:recallEnemyAgroAllowed(victim) then
  return
end
if not ctx:enterRoomAllowed(ch, fnd_room) then
  return
end

ctx:spellAct("kCastDisappearToRoom", victim, nil, nil, true, true)
ctx:moveCharacter(victim, fnd_room)
ctx:spellAct("kCastAppearToRoom", victim, nil, nil, true, false)
ctx:lookAtRoom(victim)
ctx:runGreetTriggers(victim)
