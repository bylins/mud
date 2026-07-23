return function(ctx)
	local ch = ctx.caster
	if ctx.ovict == nil then
		return true
	end

	local is_god = ch:isGod()
	local tmp_lvl = is_god and 300 or math.abs(ctx.level)
	local chance = is_god and 100 or (40 + math.max((ch:intellect() - 25) * 2, 0))

	-- The chance/budget formulas are computed here in Lua, but the roll itself and the
	-- find-budget bookkeeping happen inside the primitives, per object/item, in the same
	-- order as the C++ fallback (spell_locate_object.cpp, house.cpp) -- this keeps a
	-- controlled/seeded RNG producing identical results to the fallback.
	local world_result = ctx:locateObjectCandidates(ctx.argument, chance, tmp_lvl)
	for _, candidate in ipairs(world_result.candidates) do
		ctx:sendRawText(candidate.message, ch)
	end

	local budget = world_result.remainingBudget
	if budget > 0 then
		local chest_result = ctx:locateClanChest(ctx.argument, chance, budget)
		for _, message in ipairs(chest_result.candidates) do
			ctx:sendRawText(message, ch)
		end
		budget = chest_result.remainingBudget
	end

	if budget == tmp_lvl then
		ctx:sendSpellMessage("kCustomMsgOne", ch)
	end
	return true
end
