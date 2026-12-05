return function(ctx)
  if ctx.caster == nil or ctx.cvict == nil then
    return true
  end

  local modifier = ctx:antiSavingModifier(ctx.cvict)
  if ctx.caster.uid ~= ctx.cvict.uid and not ctx:pkAgroAction(ctx.cvict) then
    return true
  end

  if ctx.cvict:hasAffect("kBless") then
    modifier = modifier - 25
  end

  if not ctx:isFearImmune(ctx.cvict) and not ctx:saving(ctx.cvict, "kWill", modifier) then
    ctx:flee(ctx.cvict)
  end
  return true
end
