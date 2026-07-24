-- Guardian-angel mob vnum (see gameplay/handlers/summon_tutelar.cpp)
local kMobVnum = 108

local kMaleIdentity = {
	sex = "male",
	aliases = "Небесный защитник",
	nom = "Небесный защитник",
	gen = "Небесного защитника",
	dat = "Небесному защитнику",
	acc = "Небесного защитника",
	ins = "Небесным защитником",
	pre = "Небесном защитнике",
	npcName = "Небесный защитник",
	longDescr = "Небесный защитник летает тут.\r\n",
	description = "Сияющая призрачная фигура о двух крылах.\r\n",
}

local kFemaleIdentity = {
	sex = "female",
	aliases = "Небесная защитница",
	nom = "Небесная защитница",
	gen = "Небесной защитницы",
	dat = "Небесной защитнице",
	acc = "Небесную защитницу",
	ins = "Небесной защитницей",
	pre = "Небесной защитнице",
	npcName = "Небесная защитница",
	longDescr = "Небесная защитница летает тут.\r\n",
	description = "Сияющая призрачная фигура о двух крылах.\r\n",
}

return function(ctx)
	local ch = ctx.caster
	if ch == nil then
		return true
	end

	ctx:stopFollowersWithFlag(ch, "kTutelar", "charmlost")

	local effCha = ctx:effectiveCha(ch)

	-- 50 at 16 charisma, 101 at 50 charisma.
	if ctx:roll(1, 100) > math.floor(26.0 + 1.5 * effCha) then
		ctx:spellAct("kCustomMsgOne", ch, nil, nil, false, true, "toChar")
		ctx:spellAct("kCustomMsgOne", ch, nil, nil, false, true, "toRoom")
		return true
	end

	local handle = ctx:createSummonedMob(kMobVnum)
	if handle == nil then
		ctx:sendSpellMessage("kCustomMsgTwo", ch)
		return true
	end

	ctx:clearMinionTalents(handle)

	local durationBase = math.floor(10.0 + 0.25 * effCha)  -- 14 min at 16 charisma, 22 min at 50 charisma.
	local duration = ctx:calcMobDuration(handle, durationBase)
	ctx:addMobAffect(handle, "kHelper", duration, true)
	ctx:addMobAffect(handle, "kFly", duration, true)
	ctx:addMobAffect(handle, "kInfravision", duration, true)
	ctx:addMobAffect(handle, "kSanctuary", duration, true)

	-- 0.72 shield at 16 charisma, 1 shield at 23 charisma, 45 for 2 shields.
	local shieldsCount = math.floor(effCha * 0.0454)
	if shieldsCount > 0 then
		ctx:setMobFlag(handle, "kNoHold")
		ctx:addMobAffect(handle, "kAirShield", duration, true)
	end
	if shieldsCount > 1 then
		ctx:addMobAffect(handle, "kIceShield", duration, true)
	end
	if shieldsCount > 2 then
		ctx:addMobAffect(handle, "kFireShield", duration, true)
	end

	local casterIsFemale = ctx:isFemale(ch)
	if casterIsFemale then
		ctx:setMobIdentity(handle, kMaleIdentity)
	else
		ctx:setMobIdentity(handle, kFemaleIdentity)
	end

	ctx:setMobStat(handle, "str", 1 + math.floor(0.6875 * effCha))
	ctx:setMobStat(handle, "dex", 1 + math.floor(1.0 * effCha))
	ctx:setMobStat(handle, "con", 1 + math.floor(1.0625 * effCha))
	ctx:setMobStat(handle, "intel", math.max(50, 1 + math.floor(1.5625 * effCha)))
	ctx:setMobStat(handle, "wis", 1 + math.floor(0.6 * effCha))
	ctx:setMobStat(handle, "cha", 1 + math.floor(1.375 * effCha))

	ctx:setMobStat(handle, "weight", 150)
	ctx:setMobStat(handle, "height", 200)
	ctx:setMobStat(handle, "size", 65)
	ctx:setMobStat(handle, "hr", 1)
	ctx:setMobStat(handle, "ac", math.floor(100 + (-2.5) * effCha))
	ctx:setMobStat(handle, "dr", 0)
	ctx:setMobStat(handle, "armour", math.floor(0 + 0.5 * effCha))

	ctx:setMobDamageDice(handle, 1, 1, 0)
	ctx:setMobStat(handle, "hp", math.floor(360 + 40 * effCha))
	ctx:zeroSummonedMobResources(handle)
	ctx:setMobStandingPosition(handle)

	ctx:setMobSkill(handle, "kRescue", math.floor(20.0 + 2.5 * effCha))
	ctx:setMobSkill(handle, "kAwake", math.floor(2 + 4 * effCha))
	ctx:setMobSkill(handle, "kMultiparry", math.floor(2 + 2 * effCha))

	local baseSpell = 2 + shieldsCount
	ctx:setMobSpellMemory(handle, "kCureBlind", baseSpell)
	ctx:setMobSpellMemory(handle, "kRemoveHold", baseSpell)
	ctx:setMobSpellMemory(handle, "kRemovePoison", baseSpell)
	ctx:setMobSpellMemory(handle, "kHeal", math.floor(0 + 0.12 * effCha))
	ctx:setMobHaveSpell(handle)
	ctx:syncAwakePreference(handle)

	ctx:setMobStat(handle, "likes", 100)
	ctx:setMobFlag(handle, "kCorpse")
	ctx:setMobFlag(handle, "kTutelar")
	ctx:setMobFlag(handle, "kSummoned")
	ctx:setMobFlag(handle, "kCompanion")
	ctx:setMobFlag(handle, "kLightingBreath")
	ctx:setMobStat(handle, "level", ch:level())

	ctx:placeSummonedMob(handle, ch)
	if casterIsFemale then
		ctx:mobSpellAct(handle, "kCustomMsgThree", true, true)
	else
		ctx:mobSpellAct(handle, "kCustomMsgFour", true, true)
	end
	ctx:finishSummonedMob(handle)
	return true
end
