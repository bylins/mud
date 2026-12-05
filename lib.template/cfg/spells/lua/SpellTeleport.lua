return function(ctx)
  local ch = ctx.caster
  if ch == nil then
    return true
  end

  if not ch:isGod() and ch:hasAffect("kNoTeleport") then
    ctx:sendSpellMessage("kSummonFail", ch)
    return true
  end

  local fnd_room = ctx:randomZoneRoom(ch, ch.roomVnum)
  if fnd_room == nil then
    ctx:sendSpellMessage("kSummonFail", ch)
    return true
  end

  if not ctx:enterRoomAllowed(ch, fnd_room) then
    return true
  end

  ctx:spellAct("kCastDisappearToRoom", ch, nil, nil, false, false)
  ctx:moveCharacter(ch, fnd_room)
  ctx:spellAct("kCastAppearToRoom", ch, nil, nil, false, false)
  ctx:lookAtRoom(ch)
  ctx:runGreetTriggers(ch)
  return true
end
