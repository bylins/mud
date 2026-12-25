#ifndef ABILITY_ROLLSYSTEM_HPP_INCLUDED_
#define ABILITY_ROLLSYSTEM_HPP_INCLUDED_

/*
	Классы, реализующие базовые броски на успех и провал
	навыков (technique), а также хранение результатов броска.

	Черновой варитант. 6.10.2019
*/

#include "abilities_constants.h"
#include "engine/entities/entities_constants.h"
#include "gameplay/skills/skills.h"
#include "abilities_items_set.h"

#include <string>

class CharData;

namespace abilities_roll {

class AbilityRoll {
 protected:
	CharData *actor_{nullptr};
	abilities::EAbility ability_{abilities::EAbility::kUndefined};
	ESkill base_skill_{ESkill::kUndefined};
	int actor_rating_{0};
	int chance_{0};
	int success_degree_{0};
	bool success_{false};
	bool critical_fail_{false};
	bool critical_success_{false};
	bool wrong_conditions_{false};
	std::string deny_msg_{"Если вы это прочитали, значит, у кодера проблема.\r\n"};

	AbilityRoll() = default;

	void Init(CharData *actor, abilities::EAbility ability_id);
	virtual void ProcessingResult(int result, int roll);
	virtual void PerformAbilityTest();
	virtual void DetermineBaseSkill();
	virtual bool TryRevealWrongConditions();
	virtual bool RevealCritsuccess(int roll);
	virtual bool RevealCritfail(int roll);
	virtual bool IsActorCantUseAbility();
	virtual bool IsActorMoraleFailure() = 0;
	virtual int CalcTargetRating() = 0;
	virtual int CalcRollBonus() = 0;
	virtual int CalcBaseSkillRating() = 0;
	virtual int CalcActorRating();
	// Внешняя надбавка к шансу в процентных пунктах (у строя -- от лидера).
	virtual double CalcChanceBonus() { return 0.0; };
	virtual int CalcBaseDamage();
	virtual int CalcAddDamage();
	virtual int CalcAbilityDamageBonus(int dmg);
	virtual int CalcSuccessDegreeDamageBonus(int dmg);
	virtual int CalcSituationalDamageBonus(int dmg);
	virtual void TrainBaseSkill(bool success) = 0;

 public:
	[[nodiscard]] bool IsSuccess() const { return success_; };
	[[nodiscard]] bool IsCriticalFail() const { return critical_fail_; };
	[[nodiscard]] bool IsCriticalSuccess() const { return critical_success_; };
	[[nodiscard]] bool IsWrongConditions() const { return wrong_conditions_; };
	//[[nodiscard]] ESkill GetBaseSkill() const { return base_skill_; };
	[[nodiscard]] int GetSuccessDegree() const { return success_degree_; };
	[[nodiscard]] int GetActorRating() const { return actor_rating_; };
	[[nodiscard]] int GetChance() const { return chance_; };
	[[nodiscard]] abilities::EAbility GetAbilityId() { return ability_; };
	[[nodiscard]] CharData *GetActor() { return actor_; };
	void SendDenyMsgToActor();
};

//  -------------------------------------------------------

class AgainstRivalRoll : public AbilityRoll {
 protected:
	CharData *rival_{nullptr};

	void TrainBaseSkill(bool success) override;
	int CalcTargetRating() override;
	int CalcBaseSkillRating() override;
	int CalcRollBonus() override;
	bool IsActorMoraleFailure() override;

 public:
	void Init(CharData *actor, abilities::EAbility ability_id, CharData *victim);
	CharData *GetRival() { return rival_; };
	// issue.instant-death: the raw opposed morale/luck contest, callable without an instance.
	// Returns true if `actor` WINS against `vict`; IsActorMoraleFailure() is its inverse.
	static bool OppositeLuckTest(CharData *actor, CharData *vict);
	// То же по готовым значениям удачи (calc_morale) -- например, против соперника без удачи, когда его нет.
	static bool OppositeLuckTest(int actor_morale, int rival_morale);

	AgainstRivalRoll() = default;
};

//  -------------------------------------------------------

// Бросок "держать строй": обычный бросок против защиты моба плюс надбавка строя и лидера
// (gameplay/fight/group_formation.h), которую считает вызывающий и передает готовой.
class FormationRoll : public AgainstRivalRoll {
 protected:
	double CalcChanceBonus() override { return bonus_; };

 private:
	double bonus_{0.0};

 public:
	explicit FormationRoll(double bonus) : bonus_(bonus) {};
};

// Держащий удерживает своего моба тем же броском "держать строй", но без прокачки: умение растет
// только на настоящем перехвате строем, а таких бросков за бой во много раз меньше.
class HolderKeepRoll : public FormationRoll {
 protected:
	void TrainBaseSkill(bool /*success*/) override {};

 public:
	explicit HolderKeepRoll(double bonus) : FormationRoll(bonus) {};
};

// Только рейтинг способности, без броска и без прокачки: так лидер дает строю надбавку, не
// бросая отдельно. IsSuccess() здесь значит "способность доступна".
class AbilityRatingProbe : public AgainstRivalRoll {
 protected:
	void PerformAbilityTest() override;

 public:
	void Train(bool success) { TrainBaseSkill(success); };

	AbilityRatingProbe() = default;
};

//  -------------------------------------------------------

class TechniqueRoll : public AgainstRivalRoll {
 protected:
	EEquipPos weapon_equip_position_{EEquipPos::kWield};

	int CalcAddDamage() override;
	void DetermineBaseSkill() override;
	bool CheckTechniqueKit();
	bool IsSuitableItem(const TechniqueItem &item);

 public:
	[[nodiscard]] int GetWeaponEquipPosition() const { return weapon_equip_position_; };
	int CalcDamage();

	TechniqueRoll() = default;
};

}; //namespace AbilitySystem

#endif // ABILITY_ROLLSYSTEM_HPP_INCLUDED_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
