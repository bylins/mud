#ifndef BYLINS_AFFECT_DATA_H
#define BYLINS_AFFECT_DATA_H

#include "affect_contants.h"
#include "gameplay/skills/skills.h"
#include "engine/structs/flag_data.h"
#include "engine/structs/bitset_flags.h"
#include "engine/structs/structs.h"

#include <vector>
#include <list>
#include <bitset>
#include <string>
#include <fstream>
#include <iterator>
#include <cstdint>
#include <unordered_set>
#include <unordered_map>
#include <array>
#include <set>
#include <optional>

extern std::unordered_set<CharData *> affected_mobs;

// An affect structure. //

// Maps an affect's location enum to the flag enum stored in Affect::affect_type.
// Character affects (EApply) use EAffect by default; room affects specialize this
// (see room_affects.h) to room_affects::ERoomAffect.
template<typename TLocation>
struct AffectFlagType {
	using type = EAffect;
};

template<typename TLocation>
class Affect {
 public:
	using shared_ptr = std::shared_ptr<Affect<TLocation>>;

	Affect() : duration(0), modifier(0), location(static_cast<TLocation>(0)),
			   battleflag(), caster_id(0),
			   apply_time(0) {};
	[[nodiscard]] bool removable() const;

	int duration;    // For how long its effects will last      //
	int modifier;        // This is added to appropriate ability     //
	TLocation location;        // Tells which ability to change(APPLY_XXX) //
	BitsetFlags<EAffFlag> battleflag;       //*** SUCH AS HOLD,SIELENCE etc
	// The single flag this affect sets while active (AFF_XXX). Its enum type
	// follows the affect's location kind via AffectFlagType (EAffect for chars,
	// ERoomAffect for rooms). kUndefined/0 means the affect sets no flag.
	typename AffectFlagType<TLocation>::type affect_type{};
	long caster_id; //Unique caster ID //
	// (Бывшее поле `must_handled` мигрировало в `battleflag & kAfMustBeHandled`; занимало
	// одно и то же место в семантике и теперь не дублирует battleflag. См. EAffFlag.)
	sh_int apply_time; // Указывает сколько аффект висит (пока используется только в комнатах) //
	// Сила наложенного эффекта (потенция) на момент наложения: для заклинаний это dice +
	// skill_coeff + stat_coeff из potency_roll. Сравнивается с потенцией снимающего
	// заклинания при развеивании (CastUnaffects). У аффектов НЕ от заклинаний (умения,
	// вещи, врождённые, загруженные из файла) потенция пока 0 -- не потому, что у них нет
	// силы, а потому, что общего механизма расчёта потенции для не-заклинаний ещё нет
	// (появится в будущем); до тех пор такие аффекты снимаются легко.
	float potency{0.0f};
	// true, если аффект наложен "злым" (violent) заклинанием, т.е. это дебафф; false -- бафф.
	// Число стаков этого аффекта (issue.affect-stacks). 1 по умолчанию. Повторное наложение
	// до предела <modifier stack=N> увеличивает счётчик и суммирует модификатор; успешное
	// снятие при stacks > 1 уменьшает счётчик (и модификатор пропорционально) вместо удаления.
	int stacks{1};
	// PK-метка: для room-affect'ов kPortalTimer хранит caster_id игрока, поставившего пенту
	// в режиме мести/боя (pkPortal). Заменил поле RoomData::pkPenterUnique: связан с
	// конкретным аффектом, а не с комнатой, поэтому корректно работает с несколькими
	// пентами в одной комнате и автоматически уходит вместе с аффектом по таймеру.
	// Для char-аффектов и room-аффектов не-пента типа всегда 0; в save-файлы не пишется
	// (room-аффекты не персистентны, char-аффекты этим полем не пользуются).
	long pk_unique{0};
	// Remaining trigger CHARGES for a triggered (room/door) affect. kUnlimitedAffectCharges is the
	// default -- char affects and untriggered affects never touch this. Set on
	// impose from the spell's <affects><charges max=N>; each time a trigger executes the affect's action
	// the dispatcher decrements it, and at 0 the affect is removed. Runtime-only (not persisted).
	int charges{kUnlimitedAffectCharges};
};

template<>
bool Affect<EApply>::removable() const;

// Возможно эту структуру следует перенести в отдельный модуль для обкаста предметов.
struct obj_affected_type {
	EApply location;    // Which ability to change (APPLY_XXX) //
	int modifier;                // How much it changes by              //

	obj_affected_type() : location(EApply::kNone), modifier(0) {}

	obj_affected_type(EApply __location, int __modifier)
		: location(__location), modifier(__modifier) {}

	// для сравнения в sedit
	bool operator!=(const obj_affected_type &r) const {
		return (location != r.location || modifier != r.modifier);
	}
	bool operator==(const obj_affected_type &r) const {
		return !(*this != r);
	}
};

// issue #3971: экземпляр аффекта, который живёт своей жизнью и в слияние с накастованным не идёт --
// накастованное ложится рядом отдельным узлом. Таких три вида:
//   * вечный (duration < 0) -- врождённый баф моба из флагов прототипа: std::max(срок, -1) обратил
//     бы его во временное, а слияние сняло бы сам узел (снимается он при этом как обычно -- «разлом»);
//   * kAfFromEquipment / kAfFromSet -- волшебство надетого: вещь возвращает его только при
//     надевании, а слияние сняло бы узел, не поставив подавление на предмет;
//   * kAfCharmBond -- пакет призванного существа: слияние превращало его в обычный накастованный
//     баф, и следующее снятие уносило то, с чем существо пришло (освящение небесной защитницы).
[[nodiscard]] bool IsStandaloneAffectInstance(const Affect<EApply>::shared_ptr &affect);

// issue.4492: можно ли снять этот аффект заклинанием. Аффекты с вещей и наборов и то, что даётся
// при призыве, снимать нельзя. Врождённый баф моба можно, если у него есть флаг снятия.
[[nodiscard]] bool SpellUnaffectCanTarget(const Affect<EApply> &affect, const AffectFlags &flags);

// issue.affect-migration: "same affect" by IDENTITY (affect_type) rather than by casting spell -- for
// callers that dedup or look up affects (do_affects display, remove_random_affects).
[[nodiscard]] bool SameAffectIdentity(const Affect<EApply>::shared_ptr &a, const Affect<EApply>::shared_ptr &b);

// issue #4111: вне боя тикает аффекты мобов. kAfPulsedec считает пульсы, kAfBattledec --
// раунды боя, поэтому нужен номер пульса: раундовая единица снимается раз в kBattleRound.
void UpdateAffectOnPulse(CharData *ch, int pulse_number, int count);
// issue.3678-affect-timer: age affect + cooldown/feat timers by the offline interval at login.
void ApplyOfflineTimerAging(CharData *ch, time_t now);
void player_timed_update();
void player_affect_update();
void battle_affect_update(CharData *ch);
void mobile_affect_update();
// issue.character-affect-triggers: run one char affect's pulse/battle-pulse <actions> on its bearer
// (kPulse always, kBattlePulse only while fighting). Defined in magic.cpp. Returns true if any fired.
// Аффект берётся ПО ЗНАЧЕНИЮ: внутри тика носителя можно убить, а смерть чистит его список
// аффектов, и ссылка на элемент этого списка после первого же действия станет висячей.
bool RunCharAffectTick(CharData *ch, Affect<EApply>::shared_ptr aff);

// issue #3610: кому засчитывать урон тика повреждающего аффекта. Узлов одного типа на персонаже
// может быть несколько, с разными авторами или вовсе без автора (отравленная еда, dg-триггер,
// врожденный флаг моба), а тик достается наложенному последним. Если у него автора нет, берем его
// у любого другого узла того же типа -- иначе отравитель терял опыт за смерть жертвы от яда.
// Вынесено отдельно, чтобы правило проверялось тестами (tests/dot.death.credit.cpp).
long SelectAffectAuthorUid(const std::list<Affect<EApply>::shared_ptr> &affects,
						   const Affect<EApply>::shared_ptr &ticking);

// issue.character-affect-triggers: run an affect TYPE's <actions> matching `trig` on the bearer `ch`,
// with event.actor = `actor` (nullptr for actor-less triggers). Used for kExpired (from the affect-update
// loops, actor=null) and kDispell (from RemoveAffectAndAnnounce, actor=dispeller). Defined in magic.cpp;
// recursion is bounded by the shared trigger-action depth guard. Returns true if any action fired.
namespace talents_actions { enum class EActionTrigger; }
// event_amount/event_category feed the EventContext (kPoints: the restored amount + which category, so
// an <action base="tag"> can scale off it and a <trigger category=> action is filtered to that category;
// event_category = -1 means no category, matching every action). Defaults keep kExpired/kDispell callers
// unchanged.
bool RunCharAffectTrigger(CharData *ch, EAffect affect_type, talents_actions::EActionTrigger trig,
						  CharData *actor = nullptr, int event_amount = 0, int event_category = -1);

// issue.character-affect-triggers: fire the dying char's kDeath actions (from die(), before raw_kill;
// killer = the credited killer, may be null). Returns true if an affect PREVENTED the death (a kDeath
// action resolved a <trigger return="0"/> "block"). A preventing affect must heal the char itself (a
// <points><heal>); otherwise it is still at <=0 HP and dies again on the next tick. Defined in magic.cpp.
bool RunCharDeathTriggers(CharData *ch, CharData *killer);

// issue.magus-veil: the bearer died for good -- pay the CASTERS of its affects that carry kBearerDeath
// actions (from die(), after kDeath declined to prevent the death, before raw_kill). Each matching action
// runs as the caster (found by Affect::caster_id) when its <trigger flags=> conditions hold. Defined in
// affect_triggers.cpp.
void RunBearerDeathTriggers(CharData *bearer, CharData *killer);

void affect_total(CharData *ch);
void affect_modify(CharData *ch, EApply loc, int mod, EAffect bitv, bool add);
// issue #4005: per-instance пометки передаются типизированным набором (AffectFlags), а не словом:
// флаги аффектов живут в четырёх плоскостях, и в 32-битное слово влезает только нулевая.
// recalc = false: пересчёт не делается, вызывающий ОБЯЗАН позвать affect_total сам.
Affect<EApply>::shared_ptr affect_to_char(CharData *ch, const Affect<EApply> &af, const AffectFlags &extra_battleflag = {}, bool recalc = true);
// #3675: то же, но флаги экземпляра берутся как есть, без affects.xml. Для аффекта, флаги которого
// заданы явно: dgaffect с параметром флагов и загрузка из сейва, где флаги записаны (поле '@').
void affect_to_char_with_own_flags(CharData *ch, const Affect<EApply> &af);
// #3675: ImposeAffect для аффекта с явными флагами: тот же тип (и та же location у apply) уже висит --
// берутся большие прибавка и срок и новые флаги; иначе affect_to_char_with_own_flags.
void ImposeAffectWithOwnFlags(CharData *ch, const Affect<EApply> &af);
// #3675: флаги экземпляра не совпадают с affects.xml для его типа -- заданы явно или вызывающий
// добавил свои пометки. Такие флаги сейв записывает (поле '@') и загрузка берёт как есть. Пока
// таблица affects.xml не загружена (юнит-тесты), своими считаются только флаги старших плоскостей.
[[nodiscard]] bool AffectHasOwnFlags(const Affect<EApply> &af);

// issue #4005: пометки, которые ставит ВЫЗЫВАЮЩИЙ и которые воронка обязана сохранить, в отличие от
// свойств аффекта -- те приходят из affects.xml по affect_type. Возвращает их подмножество из
// набора, принесённого вызывающим. Перечень: kAfFailed, kAfCharmBond, kAfFromEquipment, kAfFromSet.
[[nodiscard]] AffectFlags PerInstanceAffectFlags(const AffectFlags &caller_flags);
Affect<EApply>::shared_ptr affect_to_char_no_recalc(CharData *ch, const Affect<EApply> &af);   // caller MUST affect_total after
class ObjData;
// issue.equipment-affects-improve: materialize a worn item's timer-bearing equipment affects as
// real Affects (kAfFromEquipment, caster_id = item id); and strip an item's materialized affects.
void MaterializeEquipmentAffects(CharData *ch, ObjData *obj, bool announce = true);
void MaterializeEquipmentAffect(CharData *ch, ObjData *obj, EAffect affect_type, bool announce = true);
void RemoveEquipmentAffects(CharData *ch, long source_id);
// issue #3988: вернуть аффекты надетых вещей, узлы которых пропали мимо подавления на предмете
// (чистка списка аффектов, смерть, обнуление). Зовётся с тика point_update; у наборов ту же работу
// делает reconcile_set_affects. Возвращает true, если что-то восстановлено (пересчёт внутри).
bool ReconcileEquipmentAffects(CharData *ch);
// Надетые вещи, дающие персонажу этот аффект -- узлом с kAfFromEquipment или своими флагами
// волшебства (у беструбных аффектов узла нет, их выводит каждый пересчёт). Пусто, если таких
// вещей нет. Заведено для команды "появиться": волшебство вещи ей не подчиняется, и вместо "вы
// теперь видны" честнее назвать вещи -- все сразу, иначе игрок снимает их по одной. Аффект
// любой, не только скрывающий.
std::vector<ObjData *> FindEquipmentAffectSources(CharData *ch, EAffect affect_type);
void RemoveAffectFromChar(CharData *ch, EAffect affect_type);
// issue.equipment-affects-improve: like RemoveAffectFromChar, but keeps affects materialized
// from worn equipment (kAfFromEquipment) -- used by Appear() so an aggressive action strips
// castable invisibility/hide while an item's permanent invisibility survives (affect_total
// re-derives its flag after the fight; it is suppressed while GET_ENEMY is set).
void RemoveAffectFromCharExceptEquipment(CharData *ch, EAffect affect_type);
void RemoveAffectFromCharAndRecalculate(CharData *ch, EAffect affect_type);
// issue.affect-migration: un-charm -- remove the whole charm package (affects flagged kAfCharmBond) and,
// for an NPC, schedule extraction + clear hire price. Replaces RemoveAffectFromChar(ESpell::kCharm).
void RemoveCharmBond(CharData *ch, bool recalculate = false);
// issue #4002: продлить ВЕСЬ пакет призванного до указанного срока, а не только саму привязку.
// Флаг kAfCharmBond носят и прибавки существа, поэтому продлевать надо их вместе с привязкой.
void ExtendCharmBond(CharData *ch, int duration);
void RemoveCurableAffects(CharData *ch);
// issue #3988: снять всё, что снимается магией. Отбор тот же, что у заклинаний снятия: аффекту
// нужен kAfCurable или kAfDispellable. Волшебство надетого (kAfFromEquipment, kAfFromSet) и пакет
// призванного существа (kAfCharmBond) остаются на месте; врождённые бафы моба снимаются.
// Возвращает true, если что-то снято; пересчёт параметров -- за вызывающим.
bool RemoveDispellableAffects(CharData *ch);
// True if `vict` carries a real (non-failed) affect of this affect_type cast by `ch`.
bool IsAffectedWithCasterId(CharData *ch, CharData *vict, EAffect affect_type);
// True if `ch` carries a real (non-failed) affect of this affect_type -- the affect STRUCTURE
// itself, unlike AFF_FLAGGED which is ALSO set by worn equipment (EEquipmentAffect) and a mob's
// innate proto flags. EAffect-keyed (decoupled from the casting spell); the successor to
// IsAffectedBySpell for "does ch currently have this effect" queries.
bool IsAffected(CharData *ch, EAffect affect_type);
// Like IsAffected but ALSO counts failed-attempt markers (affects carrying kAfFailed): true if ch
// has ANY affect of this affect_type -- a working effect OR a lingering failed attempt. Use for the
// "already attempting" anti-spam checks (hide/camouflage): a failed try must still block a retry,
// and the player must not be able to tell a real effect from a failed one.
bool IsAffectedOrAttempting(CharData *ch, EAffect affect_type);
// issue.affect-migration: true if ch has any REAL affect (failed-attempt markers excluded) carrying the
// given battleflag bit. For affect-CATEGORY queries -- e.g. IsAffectedWithFlag(ch, kAfPoison) tests "is
// poisoned by anything" with one flag instead of enumerating every poison spell/affect.
bool IsAffectedWithFlag(CharData *ch, EAffFlag flag);
void ImposeAffect(CharData *ch, const Affect<EApply> &af);
void ImposeAffect(CharData *ch, Affect<EApply> &af, bool add_dur, bool max_dur, bool add_mod, bool max_mod);
void ImposeAffectNoRecalc(CharData *ch, const Affect<EApply> &af);
void ImposeAffectNoRecalc(CharData *ch, Affect<EApply> &af, bool add_dur, bool max_dur, bool add_mod, bool max_mod);
void reset_affects(CharData *ch);
void reset_affects_no_recalc(CharData *ch);

// issue.mob-flag-affect-materialization: for a flag-only NPC, realize each kAfMaterialize buff FLAG it
// carries (with no matching Affect yet) as a real duration=-1 (permanent, dispellable) affect, so the
// data-driven affect system works for that mob. One affect_total() at the end if anything was added.
void MaterializeMobFlagAffects(CharData *mob);
// Materialize every NPC in the given zone (walks the zone's room rnum range).
void MaterializeZoneMobAffects(ZoneRnum zrn);
// (MarkZoneUsed -- the zone-wake hook that calls the above -- is declared in engine/entities/zone.h so
//  the world/movement call sites can use it without pulling in this heavy affect header.)
bool no_bad_affects(ObjData *obj);
bool IsNegativeApply(EApply location);
bool GetAffectNumByName(const std::string &affName, EAffect &result);
// Skill-based duration (issue.calc-duration): `caster` provides the skill (via CalcNoviceSkillBonus,
// capped at kNoviceSkillThreshold so the bonus can't grow without bound on high-level monsters);
// `victim` decides the unit (PC -> hour-to-tick conversion, NPC -> raw). skill_id == kUndefined
// skips the skill bonus entirely (flat duration). min/max keep OLD-style semantics: a 0 means
// "no clamp on that side", a positive value clamps the bonus accordingly. The previous level-based
// overload was removed once every caller migrated to this one.
// base приходит int намеренно: раньше он был unsigned, и подсчитанная вызывающим отрицательная
// база (например number(1, 31 - тело) при теле выше 31) оборачивалась в четыре миллиарда вместо
// нуля -- аффект получал вечный срок. Отрицательную базу считаем нулевой.
int CalcDuration(CharData *caster, CharData *victim, ESkill skill_id,
				 int base, unsigned skill_divisor, int min, int max, int skill_override = -1, bool raw_rounds = false);
// The duration part of CalcDuration that needs no character: the total in game hours (rounds for an
// NPC or a kAfBattledec grant) for a caster with skill value `skill` in `skill_id`. Shared with the
// Vedun estimate, so both always agree.
int CalcDurationForSkill(ESkill skill_id, int skill, int base, unsigned skill_divisor, int min, int max);

// #4520: an affect's limited charges in a player's Aff3 line -- a field "^N " after the flags field.
// Unlimited charges write nothing. The parser finds the field anywhere in the line; nullopt -- none.
std::string FormatAffectChargesField(int charges);
std::optional<int> ParseAffectChargesField(const char *line);

#endif //BYLINS_AFFECT_DATA_H
