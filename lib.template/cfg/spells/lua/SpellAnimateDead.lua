-- Necro mob vnums (see gameplay/magic/magic.h)
local kMobSkeleton = 3001
local kMobZombie = 3002
local kMobBonedog = 3003
local kMobBonedragon = 3004
local kMobBonespirit = 3005
local kMobNecrodamager = 3007
local kMobNecrotank = 3008
local kMobNecrobreather = 3009
local kLastNecroMob = 3010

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

	local corpse_mob_num = ctx:corpseMobVnum(obj)
	local pfail = 0
	local mob_num

	if corpse_mob_num <= 0 then
		mob_num = kMobSkeleton
	else
		local stats = ctx:mobPrototypeStats(corpse_mob_num)
		local corpse_level = 0
		if stats then
			pfail = 10 + stats.con * 2 - ctx:roll(1, ch:level()) - ctx:castSuccess(ch) - ctx:remort(ch) * 5
			corpse_level = stats.level
		end

		if corpse_level <= 5 then
			mob_num = kMobSkeleton
		elseif corpse_level <= 10 then
			mob_num = kMobZombie
		elseif corpse_level <= 15 then
			mob_num = kMobBonedog
		elseif corpse_level <= 20 then
			mob_num = kMobBonedragon
		elseif corpse_level <= 25 then
			mob_num = kMobBonespirit
		elseif corpse_level <= 34 then
			mob_num = kMobNecrotank
		else
			mob_num = (ctx:roll(1, 100) > 50) and kMobNecrobreather or kMobNecrodamager
		end

		local cap = ch:level() + ctx:remort(ch) + 4
		if cap < 15 and mob_num > kMobZombie then
			mob_num = kMobZombie
		elseif cap < 25 and mob_num > kMobBonedog then
			mob_num = kMobBonedog
		elseif cap < 32 and mob_num > kMobBonedragon then
			mob_num = kMobBonedragon
		end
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

	if ctx:checkSummonProtection(mob) then
		return true
	end

	if mob_num >= kMobNecrodamager and mob_num <= kLastNecroMob then
		-- Boost HP by 10% per remort, then search for the damnodice value whose "reformed charm"
		-- value matches the caster's charm-point budget (255 cap = damsize too small for this
		-- caster). Formerly boostNecroDamage; now driven from Lua via atomic get/set primitives.
		local hp = ctx:getMobStat(mob, "hp")
		ctx:setMobStat(mob, "hp", hp * (1.0 + ctx:remort(ch) / 10.0))

		local budget = ctx:charmPointBudget(ch)
		-- Read the mob's reformed-charm value BEFORE overriding damnodice to 1 (matches the C++
		-- fallback, which reads it against the freshly-read mob's prototype damnodice first).
		local mobCharms = ctx:reformedCharmiceHp(mob)
		local numDice = 1
		ctx:setMobStat(mob, "damnodice", numDice)
		while budget > mobCharms and numDice <= 255 do
			numDice = numDice + 1
			ctx:setMobStat(mob, "damnodice", numDice)
			mobCharms = ctx:reformedCharmiceHp(mob)
		end
		numDice = numDice - 1
		ctx:setMobStat(mob, "damnodice", numDice)

		if numDice == 255 then
			ctx:sendRoomText(ch, "Темные искры пробежали по земле... И исчезли...")
		else
			ctx:sendRoomText(ch, "Темные искры пробежали по земле. Кажется сама СМЕРТЬ наполняет это тело силой!")
		end
	end

	if not ctx:checkCharmiceLimit(mob) then
		ctx:abortNecroMob(mob, obj)
		return true
	end

	local duration = ctx:finalizeSummonedMob(mob)

	-- Formerly enhanceAnimateDead: mark undead, per-tier rescue grants for kLoyalAssist/
	-- kHauntingSpirit, and a high-wisdom (75+) IceShield -- not charm-bonded, since this affect
	-- must not unravel when/if the mob's charm bond breaks.
	ctx:setMobFlag(mob, "kUndead")
	if mob_num == kMobSkeleton and ctx:hasFeat(ch, "kLoyalAssist") then
		ctx:setMobSkill(mob, "kRescue", 100)
	end
	if mob_num == kMobBonespirit and ctx:hasFeat(ch, "kHauntingSpirit") then
		ctx:setMobSkill(mob, "kRescue", 120)
	end
	local effWis = ctx:effectiveWis(ch)
	if effWis >= 75 then
		ctx:addMobAffect(mob, "kIceShield", duration * (1 + ctx:remort(ch)), false)
	end

	ctx:finishNecroMob(mob, obj)
	return true
end
