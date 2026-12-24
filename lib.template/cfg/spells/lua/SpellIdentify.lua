if ctx.caster == nil then
  return
end

if ctx.ovict ~= nil then
  ctx:identifyObject(ctx.ovict, 100)
  return
end

if ctx.cvict == nil then
  return
end
if ctx:testerIdentifyCharacter(ctx.cvict) then
  return
end
if ctx.cvict.uid ~= ctx.caster.uid then
  ctx:sendSpellMessage("kWrongTarget", ctx.caster)
  return
end
if ctx.cvict:level() < 3 then
  ctx:sendSpellMessage("kCustomMsgOne", ctx.caster)
  return
end

ctx:identifyCharacter(ctx.cvict, 100)
