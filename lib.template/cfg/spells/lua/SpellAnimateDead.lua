local kMobSkeleton = 3001
local kMobBonespirit = 3005

return function(ctx)
  local ch = ctx.caster
  if ch == nil then
    return true
  end

  if ch:hasAffect("kCharmed") then
    ctx:sendSpellMessage("kSummonCharmed", ch)
    return true
  end

  local obj = ctx.ovict
  if obj == nil or not ctx:isCorpse(obj) then
    ctx:spellAct("kSummonNoCorpse", ch, nil, nil, false, false, "toChar")
    return true
  end

  local corpse_mob_num = ctx:corpseMobVnum(obj)
  local pfail = 0
  local mob_num

  if corpse_mob_num <= 0 then
    mob_num = kMobSkeleton
  else
    local stats = ctx:mobPrototypeStats(corpse_mob_num)
    local corpse_level = 0
    if stats then
      pfail = 10 + stats.con * 2 - ctx:roll(1, ch:level()) - ctx:castSuccess(ch) - ctx:remort(ch) * 5
      corpse_level = stats.level
    end

    mob_num = ctx:pickUndeadTier(corpse_level)
  end

  if not ch:isImmortal() and ctx:roll(0, 101) < pfail then
    local fail_sticks = not ctx:hasFeat(ch, "kFavorOfDarkness") or ctx:roll(0, 3) == 0
    if fail_sticks then
      ctx:sendSpellMessage("kSummonFail", ch)
      ctx:extractCorpseObject(obj)
      return true
    end
  end

  mob_num = ctx:fitUndeadTier(mob_num)
  if mob_num == 0 then
    ctx:sendRawText("Вы не сможете управлять столькими последователями.\r\n", ch)
    ctx:extractCorpseObject(obj)
    return true
  end

  local mob = ctx:createNecroMob(mob_num)
  if mob == nil then
    ctx:sendSpellMessage("kSummonNoProto", ch)
    return true
  end

  if ctx:checkSummonProtection(mob) then
    return true
  end

  ctx:setupUndeadStats(mob)

  if not ctx:checkCharmiceLimit(mob) then
    ctx:abortNecroMob(mob, obj)
    return true
  end

  local duration = ctx:finalizeSummonedMob(mob)

  -- Per-tier rescue grants, and a high-wisdom (75+) IceShield tied to the charm bond.
  ctx:setMobFlag(mob, "kUndead")
  if mob_num == kMobSkeleton and ctx:hasFeat(ch, "kLoyalAssist") then
    ctx:setMobSkill(mob, "kRescue", 100)
  end
  if mob_num == kMobBonespirit and ctx:hasFeat(ch, "kHauntingSpirit") then
    ctx:setMobSkill(mob, "kRescue", 120)
  end
  local effWis = ctx:effectiveWis(ch)
  if effWis >= 75 then
    ctx:addMobAffect(mob, "kIceShield", duration * (1 + ctx:remort(ch)), true)
  end

  ctx:applyUndeadGrants(mob, duration)
  ctx:finishNecroMob(mob, obj)
  return true
end
