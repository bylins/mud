return function(ctx)
  local ch = ctx.caster
  local is_god = ch:isGod()
  local tmp_lvl = is_god and 300 or math.abs(ctx.level)
  local chance = is_god and 100 or (40 + math.max((ch:intellect() - 25) * 2, 0))

  -- The roll and find-budget bookkeeping happen per-item inside the primitives, in the same
  -- order as the C++ fallback, to keep a seeded RNG in parity with it.
  local world_result = ctx:locateObjectCandidates(ctx.argument, chance, tmp_lvl)
  for _, candidate in ipairs(world_result.candidates) do
    ctx:sendRawText(candidate.message, ch)
  end

  if #world_result.candidates == 0 then
    if world_result.matched == 0 then
      ctx:sendRawText("Тяжеловато найти цель вашего заклинания!\r\n", ch)
    else
      ctx:sendSpellMessage("kCustomMsgOne", ch)
    end
  end
  return true
end
