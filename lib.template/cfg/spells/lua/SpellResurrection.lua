local ch = ctx.caster
if ch == nil then
  return
end

if ch:hasAffect("kCharmed") then
  ctx:sendSpellMessage("kSummonCharmed", ch)
  return
end

local obj = ctx.ovict
if obj == nil or not ctx:isCorpse(obj) then
  ctx:spellAct("kSummonNoCorpse", ch, nil, nil, false, false, "toChar")
  return
end

local mob_num = ctx:corpseMobVnum(obj)
if mob_num <= 0 then
  ctx:sendSpellMessage("kResurrectBadCorpse", ch)
  return
end

local pfail = 0
local stats = ctx:mobPrototypeStats(mob_num)
if stats then
  pfail = 10 + stats.con * 2 - ctx:roll(1, ch:level()) - ctx:castSuccess(ch) - ctx:remort(ch) * 5
end

if not ch:isImmortal() and ctx:roll(0, 101) < pfail then
  local fail_sticks = not ctx:hasFeat(ch, "kFavorOfDarkness") or ctx:roll(0, 3) == 0
  if fail_sticks then
    ctx:sendSpellMessage("kSummonFail", ch)
    ctx:extractCorpseObject(obj)
    return
  end
end

local mob = ctx:createNecroMob(mob_num)
if mob == nil then
  ctx:sendSpellMessage("kSummonNoProto", ch)
  return
end

ctx:renameAsUndead(mob)

if ctx:checkSummonProtection(mob) then
  return
end

if not ctx:checkCharmiceLimit(mob) then
  ctx:abortNecroMob(mob, obj)
  return
end

ctx:finalizeSummonedMob(mob)
ctx:finishNecroMob(mob, obj)
