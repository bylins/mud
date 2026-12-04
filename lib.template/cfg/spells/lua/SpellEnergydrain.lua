return function(ctx)
  if ctx.caster == nil or ctx.cvict == nil then
    return true
  end

  local is_self = ctx.caster.uid == ctx.cvict.uid
  local modifier = ctx:antiSavingModifier(ctx.cvict)
  if not is_self and not ctx:pkAgroAction(ctx.cvict) then
    return true
  end

  if is_self or not ctx:saving(ctx.cvict, "kWill", modifier) then
    ctx:forgetSpells(ctx.cvict)
    ctx.cvict:send("Внезапно вы осознали, что у вас напрочь отшибло память.")
  else
    ctx:sendSpellMessage("kNoeffect", ctx.caster)
  end
  return true
end
