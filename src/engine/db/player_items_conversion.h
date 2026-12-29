/**
 \file player_items_conversion.h - a part of the Bylins engine.
 \brief issue #4489: the one-time conversion of player items to named values.
 \details Items in rent files, depots, clan chests, the exchange and parcels were saved with ValN tags,
          the raw slots of their type. The reader still understands them and moves them into keys; the
          conversion reads every store once and writes it back with keys only, so that the old reader
          can go. It runs from the boot option -P after the whole world is loaded (items are diffs
          against their prototypes), and refuses to run twice (state/obj_values_converted).
*/

#ifndef BYLINS_SRC_ENGINE_DB_PLAYER_ITEMS_CONVERSION_H_
#define BYLINS_SRC_ENGINE_DB_PLAYER_ITEMS_CONVERSION_H_

#include <string>

namespace player_items {

struct RecordsConversion {
	int rewritten{0};
	// Records that could not be read (no prototype, a broken record): written back as they were.
	int kept{0};
};

// Reads the item records of TEXT (a rent file, a depot) one by one and writes each back with the
// current writer. Anything before the first record and from the end mark on is kept as it is.
[[nodiscard]] std::string ConvertItemRecords(const std::string &text, RecordsConversion &result);

// Converts every store of player items. Returns the number of errors; -1 -- it has already run.
int ConvertAll();

}  // namespace player_items

#endif  // BYLINS_SRC_ENGINE_DB_PLAYER_ITEMS_CONVERSION_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
