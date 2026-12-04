return function(ctx)
  local ch = ctx.caster
  local victim = ctx.cvict
  if victim == nil or ch == nil then
    return true
  end

  if victim.uid == ch.uid then
    ctx:sendSpellMessage("kCustomMsgOne", ch)
  elseif not victim.isNpc then
    ctx:sendSpellMessage("kCustomMsgTwo", ch)
    if not ctx:pkAgroAction(victim) then
      return true
    end
  elseif not ch:isImmortal()
      and (victim:hasAffect("kSanctuary") or ctx:hasMobFlag(victim, "kProtect")) then
    ctx:sendSpellMessage("kResurrectConsecrated", ch)
  elseif not ch:isImmortal()
      and (victim:hasAffect("kGodsShield") or ctx:hasMobFlag(victim, "kProtect")) then
    ctx:sendSpellMessage("kResurrectProtected", ch)
  elseif not ch:isImmortal() and ctx:hasMobFlag(victim, "kNoCharm") then
    ctx:sendSpellMessage("kResurrectNoPower", ch)
  elseif ch:hasAffect("kCharmed") then
    ctx:sendSpellMessage("kSummonCharmed", ch)
  elseif victim:hasAffect("kCharmed")
      or ctx:hasMobFlag(victim, "kAgressive")
      or ctx:hasMobFlag(victim, "kAgressiveMono")
      or ctx:hasMobFlag(victim, "kAgressivePoly")
      or ctx:hasMobFlag(victim, "kAgressiveDay")
      or ctx:hasMobFlag(victim, "kAggressiveNight")
      or ctx:hasMobFlag(victim, "kAgressiveFullmoon")
      or ctx:hasMobFlag(victim, "kAgressiveWinter")
      or ctx:hasMobFlag(victim, "kAgressiveSpring")
      or ctx:hasMobFlag(victim, "kAgressiveSummer")
      or ctx:hasMobFlag(victim, "kAgressiveAutumn") then
    ctx:sendSpellMessage("kSummonFail", ch)
  elseif ctx:isHorse(victim) then
    ctx:sendSpellMessage("kSummonWarhorse", ch)
  elseif ctx:hasEnemy(victim) or victim:position() < 5 then
    -- kRest = 5 (see engine/entities/entities_constants.h EPosition)
    ctx:spellAct("kCustomMsgThree", ch, victim, nil, false, false, "toChar")
  elseif ctx:circleFollow(victim, ch) then
    ctx:sendSpellMessage("kCustomMsgFour", ch)
  elseif not ch:isImmortal()
      and ctx:saving(victim, "kWill", (ctx:realCha(ch) - 10) * 4 + ctx:remort(ch) * 3) then
    ctx:sendSpellMessage("kSummonFail", ch)
  else
    if not ctx:charmiceLimitOk(victim) then
      return true
    end
    if not ctx:releasePreviousMaster(victim) then
      return true
    end
    ctx:rememberCasterIfVisible(victim, ch)
    ctx:unsetMobFlag(victim, "kNoGroup")
    ctx:removeCharmBond(victim)

    local duration
    if ctx:realInt(victim) > ctx:realInt(ch) then
      duration = ctx:calcDuration(victim, ctx:realCha(ch))
    else
      duration = ctx:calcDuration(victim, ctx:realCha(ch) + ctx:roll(1, 10) + ctx:remort(ch) * 2)
    end

    local animalMaster = ctx:applyAnimalMasterIfEligible(ch, victim, duration)
    ctx:clearSummonHelpers(victim)
    if victim.isNpc then
      ctx:markAsCompanion(victim)
      ctx:setupCharmeeEquipment(victim)
      ctx:recordCharmeeAndSave(ch, victim)
    end
    ctx:addCharmedAffect(victim, duration)
    ctx:addFollower(ch, victim)
    ctx:refreshCharmiceStuff(victim, animalMaster.skillName, animalMaster.percent)
    return true
  end

  -- The reject branches above never bind a new charm, but a pre-existing charmice on `victim`
  -- still needs its magic gear refreshed on every cast attempt.
  ctx:refreshCharmiceStuff(victim)
  return true
end
