return function(ctx)
	local ch = ctx.caster
	if ch == nil then
		return true
	end

	if ch:hasAffect("kCharmed") then
		ctx:sendSpellMessage("kSummonCharmed", ch)
		return true
	end

	local obj = ctx.ovict
	if obj == nil or not ctx:isCorpse(obj) then
		ctx:spellAct("kSummonNoCorpse", ch, nil, nil, false, false, "toChar")
		return true
	end

	local mob_num = ctx:corpseMobVnum(obj)
	if mob_num <= 0 then
		ctx:sendSpellMessage("kResurrectBadCorpse", ch)
		return true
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
			return true
		end
	end

	local mob = ctx:createNecroMob(mob_num)
	if mob == nil then
		ctx:sendSpellMessage("kSummonNoProto", ch)
		return true
	end

	ctx:renameAsUndead(mob)

	-- kFuryOfDarkness: flat +20% dr/hp/hr on the resurrected mob (formerly folded into
	-- RenameAsUndead's C++ body; RenameAsUndead itself is grammar/flag plumbing only now).
	if ctx:hasFeat(ch, "kFuryOfDarkness") then
		local dr = ctx:getMobStat(mob, "dr")
		local hp = ctx:getMobStat(mob, "hp")
		local hr = ctx:getMobStat(mob, "hr")
		ctx:setMobStat(mob, "dr", dr + dr * 0.20)
		ctx:setMobStat(mob, "hp", hp + hp * 0.20)
		ctx:setMobStat(mob, "hr", hr + hr * 0.20)
	end

	if ctx:checkSummonProtection(mob) then
		return true
	end

	if not ctx:checkCharmiceLimit(mob) then
		ctx:abortNecroMob(mob, obj)
		return true
	end

	ctx:finalizeSummonedMob(mob)
	ctx:finishNecroMob(mob, obj)
	return true
end
