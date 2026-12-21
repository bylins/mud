#ifndef recalc_mob_HPP_
#define recalc_mob_HPP_

void DGRecalcZone(const char *argument);
bool RecalcMobParamsInZoneWithLevel(int zone_vnum, int remorts, int set_level, int difficulty);
void do_recalc_zone(CharData *ch, char *argument, int /*cmd*/, int /*subcmd*/);
#endif // recalc_mob_HPP__

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
