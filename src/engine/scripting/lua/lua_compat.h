#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_COMPAT_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_COMPAT_H_

extern "C" {
#include <lua.h>
}

#ifndef LUA_OK
#define LUA_OK 0
#endif

namespace lua_scripting {

inline int LuaResume(lua_State *state, int nargs) {
#if LUA_VERSION_NUM <= 501
	return lua_resume(state, nargs);
#elif LUA_VERSION_NUM <= 503
	return lua_resume(state, nullptr, nargs);
#else
	int nresults = 0;
	return lua_resume(state, nullptr, nargs, &nresults);
#endif
}

} // namespace lua_scripting

#endif
