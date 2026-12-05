return function(ctx)
  local ch = ctx.caster
  local victim = ctx.cvict
  if victim == nil then
    return true
  end

  if victim:level() > ch:level() and not ctx:isSummonable(victim) and not ctx:sameGroup(ch, victim) then
    ctx:sendSpellMessage("kSummonFail", ch)
    return true
  end

  if not ch:isGod() then
    if (not victim.isNpc and victim:level() <= 10 and ctx:remort(ch) < 9)
        or victim:isImmortal() or victim:hasAffect("kNoTeleport") then
      ctx:sendSpellMessage("kSummonFail", ch)
      return true
    end
  end

  if victim.isNpc then
    ctx:sendSpellMessage("kSummonFail", ch)
    return true
  end

  local fnd_room = ctx:portalTargetRoom(victim)
  if fnd_room == nil then
    ctx:sendSpellMessage("kSummonFail", ch)
    return true
  end

  if ch.roomVnum == fnd_room then
    ctx:sendRawText("Может, вам лучше просто потоптаться на месте?\r\n", ch)
    return true
  end

  local pk_action = ctx:pkActionTypeSummon(victim)
  local pk_portal = pk_action == "revenge" or pk_action == "fight"

  if ch:isImmortal() or ctx:isGodscursed(victim) or pk_portal
      or ((not victim.isNpc or ctx:isCharmice(ch)) and ctx:isSummonable(victim))
      or ctx:sameGroup(ch, victim) then
    if pk_portal then
      ctx:incrementPkRevenge(victim)
    end
    ctx:openPortal(victim, pk_portal)
  end
  return true
end
