return function(ctx)
  local ch = ctx.caster
  if ch == nil then
    return true
  end

  ctx:spellAct("kCustomMsgOne", ch, nil, nil, false, true, "toChar")
  ctx:spellAct("kCustomMsgOne", ch, nil, nil, false, true, "toRoom")

  -- The eligibility rule (undead-ish NPCs, or PCs with kZombieDrover) is policy that lives here
  -- in Lua; only the per-target hit sequence (runHolystrikeHit) is an atomic C++ primitive.
  for _, member in ipairs(ctx:roomCharacters(ch)) do
    local eligible
    if member.isNpc then
      eligible = ctx:hasMobFlag(member.uid, "kCorpse")
          or ctx:npcRace(member.uid) == "kZombie"
          or ctx:npcRace(member.uid) == "kBoggart"
    else
      eligible = ctx:hasFeat(member.uid, "kZombieDrover")
    end
    if eligible then
      ctx:runHolystrikeHit(ch, member.uid)
    end
  end

  ctx:spellAct("kCustomMsgTwo", ch, nil, nil, false, true, "toChar")
  ctx:spellAct("kCustomMsgTwo", ch, nil, nil, false, true, "toRoom")

  ctx:extractCorpsesInRoom(ch)
  return true
end
