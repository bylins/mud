-- kMobMentalShadow (see gameplay/magic/magic.h)
local kMobMentalShadow = 3020

return function(ctx)
  local ch = ctx.caster
  if ch == nil then
    return true
  end

  ctx:stopFollowersWithFlag(ch, "kMentalShadow")

  local effInt = ctx:effectiveInt(ch)
  if effInt < 26 and not ch:isImmortal() then
    ctx:sendSpellMessage("kCustomMsgOne", ch)
    return true
  end

  local handle = ctx:createSummonedMob(kMobMentalShadow)
  if handle == nil then
    ctx:sendSpellMessage("kSummonNoProto", ch)
    return true
  end

  local durationBase = 5 + math.floor(math.max(0, math.min(50, (effInt - 16.0) / 2)))
  local duration = ctx:calcMobDuration(handle, durationBase)
  ctx:addMobAffect(handle, "kHelper", duration, true)

  ctx:setMobStat(handle, "hp", ctx:floorScaled(100, 15, effInt - 20, (math.modf(ch.hp / 4))))
  ctx:setMobStat(handle, "ac", ctx:floorScaled(100, -1.5, effInt))

  local rank, cloak, chains = 0, false, false
  if effInt >= 28 and effInt < 32 then
    rank = 1
  elseif effInt >= 32 and effInt < 38 then
    rank = 1
    cloak = true
  elseif effInt >= 38 and effInt < 44 then
    rank = 2
    cloak = true
  elseif effInt >= 44 then
    rank = 3
    cloak = true
    chains = true
  end

  if rank > 0 then
    ctx:setMobSpellMemory(handle, "kRemoveSilence", rank)
  end
  if cloak then
    ctx:addMobAffect(handle, "kShadowCloak", duration, true)
    ctx:setMobHaveSpell(handle)
  end
  if chains then
    ctx:addMobAffect(handle, "kBrokenChains", duration, true)
  end

  ctx:syncAwakePreference(handle)
  ctx:setMobStat(handle, "level", ch:level())
  ctx:setMobFlag(handle, "kCorpse")
  ctx:setMobFlag(handle, "kMentalShadow")
  ctx:setMobFlag(handle, "kSummoned")
  ctx:setMobFlag(handle, "kCompanion")

  ctx:placeSummonedMob(handle, ch)
  ctx:setMobProtecting(handle, ch)
  ctx:mobSpellAct(handle, "kSummonToRoom", true, true)
  ctx:finishSummonedMob(handle)
  return true
end
