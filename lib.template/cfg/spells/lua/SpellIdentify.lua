return function(ctx)
  if ctx.caster == nil then
    return true
  end

  if ctx.ovict ~= nil then
    ctx:identifyObject(ctx.ovict, 100)
    return true
  end

  if ctx.cvict == nil then
    return true
  end
  if ctx:testerIdentifyCharacter(ctx.cvict) then
    return true
  end
  if ctx.cvict.uid ~= ctx.caster.uid then
    ctx:sendSpellMessage("kWrongTarget", ctx.caster)
    return true
  end
  if ctx.cvict:level() < 3 then
    ctx:sendSpellMessage("kCustomMsgOne", ctx.caster)
    return true
  end

  ctx:identifyCharacter(ctx.cvict, 100)
  return true
end
