/**
 \file enum_registry.cpp - a part of the Bylins engine.
 \brief Vedun editor: runtime enum-by-type-name registry (issue.vedun-editor Phase 2).
*/

#include "enum_registry.h"

#include "gameplay/magic/spells_constants.h"   // ESpell/EElement/EMagic/ETarget/ESpellType + NAMES_OF
#include "gameplay/magic/magic.h"               // issue.vedun-hotfix #5: *HandlerNames() registries
#include "gameplay/magic/spell_messages.h"     // ESpellMsg + NAMES_OF
#include "gameplay/skills/skill_messages.h"    // ESkillMsg + NAMES_OF
#include "gameplay/abilities/feat_messages.h"   // EFeat + EFeatMsg + NAMES_OF
#include "gameplay/mechanics/guild_messages.h"   // guilds::EMsg + NAMES_OF
#include "gameplay/ai/special_messages.h"          // specials::ESpecialMsg/EBankMsg + NAMES_OF
#include "gameplay/communication/social.h"        // ESocialMsg + NAMES_OF
#include "gameplay/fight/fight_messages.h"     // EFightMsg/EDamageSource + NAMES_OF
#include "gameplay/classes/classes_constants.h"   // ECharClass + NAME_BY_ITEM
#include "gameplay/classes/mob_classes_info.h"    // mob_classes scheme: group / combat stat names
#include "gameplay/economics/currencies.h"         // currency text_ids -> ECurrencyId
#include "gameplay/economics/shop_ext.h"            // shop item-set ids -> ShopItemSetId
#include "engine/db/global_objects.h"              // MUD::Currencies()
#include "gameplay/mechanics/rune_stones.h"      // ERuneStoneMsg + NAMES_OF
#include "engine/entities/entities_constants.h" // EPosition + NAMES_OF
#include "engine/structs/info_container.h"      // EItemMode + NAMES_OF
#include "gameplay/affects/affect_contants.h" // EAffFlag + NAMES_OF
#include "gameplay/affects/affect_messages.h"  // EAffectMsgType + NAMES_OF (affect_msg scheme)
#include "gameplay/affects/room_affects.h"       // room_affects::ERoomAffect + NAMES_OF
#include "gameplay/affects/obj_affects.h"     // obj_affects::EObjAffect + NAMES_OF
#include "gameplay/affects/equipment_affects.h"  // EEquipmentAffect + NAMES_OF
#include "gameplay/affects/room_affect_messages.h"  // ERoomAffectMsgType + NAMES_OF (room_affect_msg scheme)
#include "gameplay/abilities/ability_resources.h"
#include "gameplay/skills/skills.h"           // ESkill + NAMES_OF
#include "engine/core/config.h"               // ECommonMsg + NAMES_OF
#include "gameplay/abilities/talents_actions.h"   // HitFlagNames and the other action-token lists
#include "gameplay/mechanics/cities.h"         // MUD::Cities() -> ECityId
#include "gameplay/mechanics/region_messages.h"  // regions::ERegionMsg + NAMES_OF (region_msg scheme)

#include <algorithm>

namespace vedun {

EnumRegistry &EnumRegistry::Instance() {
	static EnumRegistry instance;
	return instance;
}

bool EnumRegistry::Known(const std::string &type_name) const {
	return registry_.find(type_name) != registry_.end();
}

const std::vector<EnumMember> *EnumRegistry::Members(const std::string &type_name) const {
	const auto it = registry_.find(type_name);
	return it == registry_.end() ? nullptr : &it->second;
}

const std::string *EnumRegistry::NameOf(const std::string &type_name, long value) const {
	if (const auto *members = Members(type_name)) {
		for (const auto &member : *members) {
			if (member.value == value) {
				return &member.name;
			}
		}
	}
	return nullptr;
}

std::optional<long> EnumRegistry::ValueOf(const std::string &type_name, const std::string &member) const {
	if (const auto *members = Members(type_name)) {
		for (const auto &entry : *members) {
			if (entry.name == member) {
				return entry.value;
			}
		}
	}
	if (const auto it = aliases_.find(type_name); it != aliases_.end()) {
		if (const auto alias = it->second.find(member); alias != it->second.end()) {
			return alias->second;
		}
	}
	return std::nullopt;
}

void RegisterEditorEnums() {
	auto &registry = EnumRegistry::Instance();
	// The enums the spell scheme references. Each needs a NAMES_OF specialization (Phase 0a);
	// extend here (and add the NAMES_OF specialization) as more schemes/enums come online.
	registry.Register<ESpell>("ESpell");
	registry.Register<EElement>("EElement");
	registry.Register<EMagic>("EMagic");
	registry.Register<ETarget>("ETarget");
	registry.Register<ESpellType>("ESpellType");
	registry.Register<EPosition>("EPosition");
	registry.Register<ESocialMsg>("ESocialMsg");
	registry.Register<EItemMode>("EItemMode");
	registry.Register<EAffFlag>("EAffFlag");
	registry.Register<ESkill>("ESkill");
	registry.Register<EResource>("EResource");   // issue.magus-veil: <points><resource id=>
	registry.Register<EBaseStat>("EBaseStat");
	registry.Register<ESaving>("ESaving");
	registry.Register<EResist>("EResist");
	registry.Register<ENpcRace>("ENpcRace");        // issue.npc-races: mob_race scheme
	registry.Register<EMobFlag>("EMobFlag");        // issue.npc-races: <mob_flags>
	registry.Register<ENpcFlag>("ENpcFlag");        // issue.npc-races: <npc_flags>
	registry.Register<EAffect>("EAffect");
	// ITEM_BY_NAME<EAffect> also takes the fixed spelling of the listed "kUndefinded" and the
	// legacy "kWirchery" (affect_contants.cpp).
	registry.AddAliases("EAffect", {{"kUndefined", to_underlying(EAffect::kUndefined)},
		{"kWirchery", to_underlying(EAffect::kWitchery)}});
	registry.Register<EApply>("EApply");
	registry.Register<ESpellMsg>("ESpellMsg");
	registry.Register<affects::EAffectMsgType>("EAffectMsgType");   // issue.unstable-hotfixes: affect_msg scheme
	registry.Register<ESkillMsg>("ESkillMsg");
	registry.Register<EFeat>("EFeat");
	registry.Register<EFeatMsg>("EFeatMsg");
	registry.Register<guilds::EMsg>("EGuildMsg");
	registry.Register<fight::EDamageSource>("EDamageSource");
	registry.Register<fight::EFightMsg>("EFightMsg");
	registry.Register<room_affects::ERoomAffect>("ERoomAffect");   // issue.room-affect-trigger-improve: room_affects scheme
	registry.Register<obj_affects::EObjAffect>("EObjAffect");     // issue.obj-affects: obj_affects scheme
	registry.Register<EEquipmentAffect>("EEquipmentAffect");      // issue.equipment-affects-vedun: equipment_affects scheme
	registry.Register<room_affects::ERoomAffectMsgType>("ERoomAffectMsgType");   // issue.unstable-hotfixes: room_affect_msg scheme
	// EObjFlag has no NAMES_OF map; register the obj-affect-relevant subset for the <obj_affect flag=> menu.
	registry.RegisterNames("EObjAffectFlag", {"kGlow", "kInvisible", "kNodrop", "kBless", "kFlying", "kPoisoned"});
	registry.RegisterNames("ECase", {"kNom", "kGen", "kDat", "kAcc", "kIns", "kPre"});
	// Inline-strcmp enums (no NAMES_OF map) registered by explicit name list -- keep in sync with
	// the parser in talents_actions.cpp (Actions::ParseAction / the align reader).
	registry.RegisterNames("EActionTarget", {"kTarFightSelf", "kTarFightVict", "kTarGroup", "kTarFoes",
		"kTarRandomFoe", "kTarRandomAlly", "kTarMinions", "kTarActor", "kTarSame", "kTarRoomThis"});
	registry.RegisterNames("EActionTrigger",
		{"kPulse", "kBattlePulse", "kEnter", "kEnterPC", "kEnterNPC", "kPick", "kUnlock", "kOpen",
		 "kClose", "kLock", "kPreHit", "kPostHit", "kWardAttack", "kKill", "kExpired", "kDispell", "kPoints",
		 "kWardDamage", "kDeath", "kWeaponHit", "kDecay", "kGet", "kDrop", "kEquip", "kUnequip", "kBearerDeath"});
	// issue.magus-veil: <trigger flags=> of a kBearerDeath action (kBearerDeathFlagByName in talents_actions.cpp).
	registry.RegisterNames("EBearerDeathFlag", {"kCasterInRoom", "kCasterInZone", "kCasterInWorld",
		"kKilledByCaster", "kKilledByAlly", "kKilledByOther", "kBearerForeign", "kBearerAlly"});
	registry.RegisterNames("EActionBase", {"kDamage", "kPoints", "kAffects", "kDispelled", "kCompetence", "tag"});
	registry.RegisterNames("EAlign", {"kGood", "kEvil", "kNeutral"});
	// <misc violent> is stored as the literal Y/N/A the spell loader parses into EViolent.
	registry.RegisterNames("EViolent", {"Y", "N", "A"});
	// mob_classes scheme. EMobClass has no NAMES_OF map; kTotal is the end sentinel.
	{
		std::vector<std::string> mob_classes;
		for (auto mob_class = EMobClass::kUndefined; mob_class < EMobClass::kTotal; ++mob_class) {
			mob_classes.push_back(NAME_BY_ITEM<EMobClass>(mob_class));
		}
		registry.RegisterNames("EMobClass", mob_classes);
	}
	registry.RegisterNames("EMobParamGroup", mob_classes::ParamGroupNames());
	registry.RegisterNames("EMobGroupMode", {"floor", "exact"});
	registry.RegisterNames("EMobCombatStat", mob_classes::CombatStatNames());
	registry.RegisterNames("ENpcResist", {"kMagicResist", "kPhysicResist", "kAffectResist"});
	// issue.vedun-hotfix #4: ERoomFlag has no NAMES_OF map (multi-int Bitvector with bit-group markers
	// + exit/sector tokens mixed in), so register the room-flag subset by name for the <room_flags>
	// flagset menu/validation (flagsets key on member names, not values).
	registry.RegisterNames("ERoomFlag", {"kDarked", "kDeathTrap", "kNoEntryMob", "kIndoors", "kPeaceful",
		"kSoundproof", "kNoTrack", "kNoMagic", "kTunnel", "kNoTeleportIn", "kGodsRoom", "kLevelGod",
		"kHouse", "kHouseCrash", "kHouseEntry", "kOlc", "kBfsMark", "kForMages", "kForSorcerers",
		"kForThieves", "kForWarriors", "kForAssasines", "kForGuards", "kForPaladines", "kForRangers",
		"kForPoly", "kForMono", "kForge", "kForMerchants", "kForMaguses", "kArena", "kNoSummonOut",
		"kNoTeleportOut", "kNohorse", "kNoWeather", "kSlowDeathTrap", "kIceTrap", "kNoRelocateIn",
		"kTribune", "kArenaSend", "kNoBattle", "kAlwaysLit", "kNoMapper", "kNoItem", "kDominationArena"});
	// issue.vedun-hotfix #5: registered spell action handlers, so the editor offers a pick-list (and
	// rejects unknown values) for <manual_cast/summon/obj_creation/alter_obj handler="...">.
	registry.RegisterNames("ManualHandler", ManualHandlerNames());
	registry.RegisterNames("SummonHandler", SummonHandlerNames());
	registry.RegisterNames("AlterObjHandler", AlterObjHandlerNames());
	registry.RegisterNames("ObjCreationHandler", ObjCreationHandlerNames());
	// issue.specials: the <special id=> tokens that may be assigned to a mob in specials.xml (the
	// mob-handler subset of ESpecial; kShop/kGuild/kBoard come from other sources, not the file).
	registry.RegisterNames("ESpecial", {"kRent", "kMail", "kBank", "kHorse", "kExchange", "kTorc",
		"kMercenary", "kOutfit", "kPuff"});
	// issue.specials Phase 2: special-procedure message enums (special_msg.xml / bank_msg.xml).
	registry.Register<specials::ESpecialMsg>("ESpecialMsg");
	registry.Register<specials::EBankMsg>("EBankMsg");
	registry.Register<specials::EMailMsg>("EMailMsg");
	registry.Register<specials::EHorseMsg>("EHorseMsg");
	registry.Register<specials::ETorcMsg>("ETorcMsg");
	registry.Register<specials::EMercMsg>("EMercMsg");
	registry.Register<specials::EExchMsg>("EExchMsg");
	registry.Register<specials::ERentMsg>("ERentMsg");
	registry.Register<specials::EShopMsg>("EShopMsg");
	registry.Register<specials::EBoardMsg>("EBoardMsg");
	registry.Register<ECommonMsg>("ECommonMsg");
	registry.Register<ERuneStoneMsg>("ERuneStoneMsg");
	// Player classes (no NAMES_OF map): build the name list 0..kLast so guild <class val=...>
	// flagsets validate against real classes.
	{
		std::vector<std::string> class_names;
		for (int c = 0; c <= to_underlying(ECharClass::kLast); ++c) {
			class_names.push_back(NAME_BY_ITEM<ECharClass>(static_cast<ECharClass>(c)));
		}
		registry.RegisterNames("ECharClass", class_names);
	}
	// Registered currency text_ids (dynamic), so any "currency=" reference (e.g. guild prices)
	// is validated against real currencies -- catches typos like a stale "kGrivna".
	{
		std::vector<std::string> currency_ids;
		// kUndefined = "inherit": a guild talent price set to it falls back to the guild-wide currency
		// (and a guild with no currency of its own falls back to gold).
		currency_ids.emplace_back("kUndefined");
		for (const auto &cur : MUD::Currencies()) {
			if (cur.GetId() >= 0) {
				currency_ids.push_back(cur.GetTextId());
			}
		}
		registry.RegisterNames("ECurrencyId", currency_ids);
	}
	// Registered shop item-set ids (dynamic): a shop's <item_set id=> is validated against --
	// and offered from -- the real catalog (cfg/economics/shop_item_sets.xml).
	{
		std::vector<std::string> item_set_ids;
		for (const auto &set : ShopExt::item_sets()) {
			item_set_ids.push_back(set->_id);
		}
		registry.RegisterNames("ShopItemSetId", item_set_ids);
	}
	registry.RegisterNames("EGender", {"kNeutral", "kMale", "kFemale", "kPoly"});
	registry.RegisterNames("ECase", {"kNom", "kGen", "kDat", "kAcc", "kIns", "kPre"});
	// issue #2689: item types (no NAMES_OF map) for piety.xml <items types=>, and how a gift is valued
	// (keep in sync with ReadMeasure in piety.cpp).
	{
		std::vector<std::string> obj_types;
		for (int type = EObjType::kLightSource; type <= EObjType::kCraftMaterial2; ++type) {
			obj_types.push_back(NAME_BY_ITEM<EObjType>(static_cast<EObjType>(type)));
		}
		registry.RegisterNames("EObjType", obj_types);
	}
	registry.RegisterNames("EPietyMeasure", {"none", "ilvl", "cost"});
	// Action-parser tokens with no enum of their own (talents_actions.cpp owns the tables).
	registry.RegisterNames("EHitFlag", talents_actions::HitFlagNames());
	registry.RegisterNames("EDmgType", talents_actions::DmgTypeNames());
	registry.RegisterNames("EPointsCategory", talents_actions::PointsCategoryNames());
	registry.RegisterNames("EBlockingMobFlag", talents_actions::BlockingMobFlagNames());
	registry.RegisterNames("ECharExtraFlag", talents_actions::BlockingExtraFlagNames());
	registry.RegisterNames("EEventTag", EventContext::TagNames());
	// Fixed keyword sets read by inline strcmp -- keep in sync with the readers named here.
	registry.RegisterNames("EActionDamageSource", {"poison"});                  // Actions::ParseDamage
	registry.RegisterNames("EDamageChangeStage", {"early", "late"});            // Actions::ParseDamageChange
	registry.RegisterNames("EDamageChangeMsg", {"crit", "none", "always"});     // Actions::ParseDamageChange
	registry.RegisterNames("EWardScope", {"all", "damage", "affect"});          // ParseWardScope
	registry.RegisterNames("EAlterObjCollateral", {"on_damage", "first_suppressed"});   // Actions::ParseAlterObj
	registry.RegisterNames("EAreaDistribution", {"kUniform", "kLinear", "kStepped"});   // Actions::ParseArea
	registry.RegisterNames("EScaleMode", {"add", "mult"});                      // animate_dead ParseStat
	registry.RegisterNames("EObjNameDesc", currencies::ObjNameDescNames());
	registry.Register<regions::ERegionMsg>("ERegionMsg");
	// <affects><affect id=> names a character affect or, for a spell cast on a room, a room affect
	// (kForbidden is both); the action parser tries both enums.
	{
		std::vector<std::string> names;
		for (const auto *list : {registry.Members("EAffect"), registry.Members("ERoomAffect")}) {
			for (const auto &member : *list) {
				if (std::find(names.begin(), names.end(), member.name) == names.end()) {
					names.push_back(member.name);
				}
			}
		}
		registry.RegisterNames("EAffectOrRoomAffect", names);
	}
	// Registered city text ids (dynamic), for references from pc_races.xml and regions.xml.
	{
		std::vector<std::string> city_ids;
		for (const auto &city : MUD::Cities()) {
			if (city.GetId() >= 0) {   // skip the kUndefined sentinel
				city_ids.push_back(city.GetTextId());
			}
		}
		registry.RegisterNames("ECityId", city_ids);
	}
}

} // namespace vedun

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
