// Copyright (c) 2011 Posvist
// Part of Bylins http://www.mud.ru


#include "cache.h"

namespace caching {

template
class Cache<CharData *>;

CharacterCache character_cache;

template
class Cache<ObjData *>;

ObjCache obj_cache;

}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
