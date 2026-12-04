return function(ctx)
  local ch = ctx.caster
  local victim = ctx.cvict
  if ch == nil or victim == nil or ch.uid == victim.uid then
    return true
  end

  if not ctx:hasDescriptor(victim) then
    ctx:sendSpellMessage("kSummonFail", ch)
  end

  if not ctx:hasValidRoom(ch) or not ctx:hasValidRoom(victim) then
    ctx:sendSpellMessage("kSummonFail", ch)
    ctx:sendToTesters("Цель в Nowhere")
    return true
  end

  if ch.isNpc and victim.isNpc then
    ctx:sendToTesters("Да ты МОБ!!!!!")
    ctx:sendSpellMessage("kSummonFail", ch)
    return true
  end

  if victim:isImmortal() then
    if ch.isNpc or (not ch.isNpc and ch:level() < victim:level()) then
      ctx:sendToTesters("Неположено сие деяние!")
      ctx:sendSpellMessage("kSummonFail", ch)
      return true
    end
  end

  if not ch.isNpc and victim.isNpc then
    if ctx:masterUid(victim) ~= ch.uid then
      ctx:sendToTesters("Чармис не ваш")
      ctx:sendSpellMessage("kSummonFail", ch)
      return true
    end
  end

  if not ch:isImmortal() then
    if not ch.isNpc or ctx:isCharmice(ch) then
      if ch:hasAffect("kGodsShield") then
        ctx:sendToTesters("Чармис под зб")
        ctx:sendSpellMessage("kResurrectProtected", ch)
        return true
      end
      if not ctx:isSummonable(victim) and not ctx:sameGroup(ch, victim) then
        ctx:sendToTesters("Чармис не в вашей группе")
        ctx:sendSpellMessage("kResurrectNoPower", ch)
        return true
      end
      if ctx:isNoRentable(victim) and not ctx:isCharmice(ch) then
        ctx:sendToTesters("Ваша жертва совсем не рентабельна!")
        ctx:sendSpellMessage("kSummonFail", ch)
        return true
      end
      -- kRest = 5 (see engine/entities/entities_constants.h EPosition)
      if ctx:hasEnemy(victim) or victim:position() < 5 then
        ctx:sendToTesters("Чармис сражается или дрыхнет")
        ctx:sendSpellMessage("kCustomMsgFour", ch)
        return true
      end
    end

    if ctx:getWait(victim) > 0 then
      ctx:sendToTesters("Чармис в лаге")
      ctx:sendSpellMessage("kSummonFail", ch)
      return true
    end

    local rooms = ctx:summonRoomsCheck(ch, victim)
    if rooms == "notice" then
      ctx:sendSpellMessage("kCustomMsgOne", ch)
      return true
    elseif rooms ~= "ok" then
      ctx:sendSpellMessage("kSummonFail", ch)
      return true
    end

    if ch.isNpc and ctx:roll(1, 100) < 30 then
      return true
    end
  end

  if not ctx:enterRoomAllowed(ch, ch.roomVnum) then
    ctx:sendToTesters("Чармис призыв запрещен триггером")
    return true
  end

  local vic_room = victim.roomVnum
  ctx:spellAct("kCastDisappearToRoom", victim, nil, nil, true, true)
  ctx:moveCharacter(victim, ch.roomVnum, false)
  ctx:prepareSummonArrival(victim)
  ctx:spellAct("kCastAppearToRoom", victim, nil, nil, true, true)
  ctx:spellAct("kCustomMsgTwo", ch, victim, nil, false, false, "toVict")
  ctx:finishSummonArrival(victim, vic_room)
  ctx:runGreetTriggers(victim)
  return true
end
