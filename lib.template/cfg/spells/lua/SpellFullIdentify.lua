return function(ctx)
  if ctx.caster == nil then
    return true
  end

  if ctx.ovict ~= nil then
    ctx:identifyObject(ctx.ovict, 400)
  elseif ctx.cvict ~= nil then
    ctx:sendSpellMessage("kWrongTarget", ctx.caster)
  end

  return true
end
