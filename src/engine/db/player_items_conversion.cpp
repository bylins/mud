/**
 \file player_items_conversion.cpp - a part of the Bylins engine.
 \brief issue #4489: the one-time conversion of player items to named values.
*/

#include "engine/db/player_items_conversion.h"

#include "engine/core/obj_handler.h"
#include "engine/db/db.h"
#include "engine/db/global_objects.h"
#include "engine/db/obj_save.h"
#include "engine/db/player_index.h"
#include "gameplay/clans/house.h"
#include "gameplay/communication/parcel.h"
#include "gameplay/economics/exchange.h"
#include "utils/file_crc.h"
#include "utils/logger.h"
#include "utils/native_text.h"

#include <fmt/format.h>

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string_view>
#include <vector>

namespace player_items {

namespace {

constexpr char kRecordStart = '#';
constexpr char kEndMark = '$';

// A record starts and the file ends only at the beginning of a line (see AtRecordBoundary in
// obj_save.cpp): inside a value '#' is an ordinary character -- savevar writes "DGsc: x 5#~".
bool AtLineStart(const std::string &text, size_t pos) {
	return pos == 0 || text[pos - 1] == '\n';
}

size_t FindLineStarting(const std::string &text, size_t from, char what) {
	for (size_t pos = text.find(what, from); pos != std::string::npos; pos = text.find(what, pos + 1)) {
		if (AtLineStart(text, pos)) {
			return pos;
		}
	}
	return std::string::npos;
}

// Lctn of the record, 0 -- none. The object can't tell: an item inside a container has Lctn -1,
// and so is "nowhere".
int RecordLocation(const std::string &record) {
	constexpr std::string_view kTag = "Lctn:";
	for (size_t pos = record.find(kTag); pos != std::string::npos; pos = record.find(kTag, pos + 1)) {
		if (AtLineStart(record, pos)) {
			return std::atoi(record.c_str() + pos + kTag.size());
		}
	}
	return 0;
}

// The record converted; empty -- it can't be read and is kept as it is.
std::string ConvertRecord(const std::string &record) {
	std::vector<char> buffer(record.begin(), record.end());
	buffer.push_back('\0');
	char *data = buffer.data();
	int error = 0;
	const auto obj = read_one_object_new(&data, &error);
	if (!obj) {
		return "";
	}
	std::string converted;
	// An error below 100 stopped the reading half-way; 100 and above is im_assign_power, after the
	// whole record was read.
	if (error == 0 || error >= 100) {
		std::stringstream out;
		write_one_object(out, obj.get(), RecordLocation(record));
		converted = out.str();
	}
	ExtractObjFromWorld(obj.get(), false);
	return converted;
}

bool ReadFile(const std::string &path, std::string &text) {
	std::ifstream file(path, std::ios::binary);
	if (!file.is_open()) {
		return false;
	}
	std::stringstream raw;
	raw << file.rdbuf();
	text = native_text::from_disk_text(raw.str());
	return true;
}

bool WriteFile(const std::string &path, const std::string &text) {
	const std::string tmp = path + ".tmp";
	{
		std::ofstream file(tmp, std::ios::binary);
		if (!file.is_open()) {
			return false;
		}
		file.write(text.data(), static_cast<std::streamsize>(text.size()));
		if (!file) {
			return false;
		}
	}
	return std::rename(tmp.c_str(), path.c_str()) == 0;
}

struct Totals {
	int files{0};
	int rewritten{0};
	int kept{0};
	int errors{0};
};

// Converts one item file of a player. Returns the converted text through TEXT (empty -- no file).
bool ConvertPlayerFile(const std::string &player, int file_type, Totals &totals, std::string &text) {
	char path[kMaxStringLength];
	text.clear();
	if (!get_filename(player.c_str(), path, sizeof(path), file_type)) {
		return true;
	}
	std::string original;
	if (!ReadFile(path, original) || original.empty()) {
		return true;    // no items
	}
	RecordsConversion result;
	text = ConvertItemRecords(original, result);
	totals.rewritten += result.rewritten;
	totals.kept += result.kept;
	if (result.kept > 0) {
		log("Obj values conversion: %s: %d item(s) could not be read and are kept as they were",
			path, result.kept);
	}
	if (!WriteFile(path, text)) {
		log("SYSERR: Obj values conversion: can't write %s", path);
		++totals.errors;
		text.clear();
		return false;
	}
	++totals.files;
	return true;
}

void ConvertPlayers(Totals &totals) {
	for (const auto &player : player_table) {
		std::string text;
		// The rent file is checked against its CRC snapshot at login.
		if (ConvertPlayerFile(player.name(), kTextCrashFile, totals, text) && !text.empty()) {
			FileCRC::update_from_content(player.uid(), FileCRC::kTextObjs, text.data(), text.size());
		}
		ConvertPlayerFile(player.name(), kPersDepotFile, totals, text);
	}
	FileCRC::save(true);
}

// The stores loaded at boot are in memory already, read through the old reader: they are saved.
void SaveLoadedStores() {
	for (const auto &clan : Clan::ClanList) {
		GlobalObjects::chest_saver().mark_dirty(clan.get());
		GlobalObjects::ingr_chest_saver().mark_dirty(clan.get());
	}
	GlobalObjects::chest_saver().run();
	GlobalObjects::ingr_chest_saver().run();
	exchange_database_save();
	Parcel::save();
}

}  // namespace

std::string ConvertItemRecords(const std::string &text, RecordsConversion &result) {
	const size_t end = FindLineStarting(text, 0, kEndMark);
	const size_t body_end = end == std::string::npos ? text.size() : end;
	size_t start = FindLineStarting(text, 0, kRecordStart);
	if (start == std::string::npos || start > body_end) {
		return text;
	}
	std::string converted = text.substr(0, start);
	while (start < body_end) {
		size_t next = FindLineStarting(text, start + 1, kRecordStart);
		if (next == std::string::npos || next > body_end) {
			next = body_end;
		}
		const std::string record = text.substr(start, next - start);
		const std::string rewritten = ConvertRecord(record);
		if (rewritten.empty()) {
			converted += record;
			++result.kept;
		} else {
			converted += rewritten;
			++result.rewritten;
		}
		start = next;
	}
	converted += text.substr(body_end);
	return converted;
}

int ConvertAll() {
	const auto &marker = MUD::StateManager().Path(state::EStateFile::kObjValuesConverted);
	if (std::ifstream(marker).good()) {
		log("Obj values conversion: already done (%s), nothing to do", marker.c_str());
		return -1;
	}
	log("Obj values conversion: start");
	Totals totals;
	ConvertPlayers(totals);
	log("Obj values conversion: %d player file(s), %d item(s) rewritten, %d kept as they were, %d error(s)",
		totals.files, totals.rewritten, totals.kept, totals.errors);
	SaveLoadedStores();
	log("Obj values conversion: clan chests, ingredient chests, the exchange and parcels saved");
	if (totals.errors == 0) {
		std::ofstream(marker) << "issue #4489: player items converted to named values\n";
	}
	return totals.errors;
}

}  // namespace player_items

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
