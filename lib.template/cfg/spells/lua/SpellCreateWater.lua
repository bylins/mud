return function(ctx)
	if ctx.caster == nil or (ctx.ovict == nil and ctx.cvict == nil) then
		return true
	end

	if ctx.ovict ~= nil then
		local container = ctx:drinkContainer(ctx.ovict)
		if container ~= nil then
			if container.amount ~= 0 and not container.isWater then
				ctx:sendSpellMessage("kItemCreationFailToChar", ctx.caster)
				return true
			end

			local water = math.max(container.capacity - container.amount, 0)
			if water > 0 then
				ctx:fillDrinkContainer(ctx.ovict, "water", water)
				ctx:spellAct("kItemCreatedToChar", ctx.caster, nil, ctx.ovict)
			end
		end
	end

	if ctx.cvict ~= nil and ctx.cvict:isPc() and not ctx.cvict:isImmortal() then
		ctx:setThirst(ctx.cvict, 0)
		ctx:sendSpellMessage("kThirstToVict", ctx.cvict)
	end

	return true
end
