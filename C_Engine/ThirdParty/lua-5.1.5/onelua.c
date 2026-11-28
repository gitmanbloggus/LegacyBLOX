/* All of Lua 5.1.5 (except the stand-alone interpreter and compiler) in one
   file, so each OpenBLOX build compiles it with one C compiler call.
   Lua must be compiled as C: as C++ it reports errors with exceptions,
   and the engine is built without them.
   Left out: io, os, debug, package and linit (scripts get base, coroutine,
   string, math and table, opened by the script runtime; the 2007 client
   exposed the same set). */
/* luaconf.h only defines the number macros the core needs when LUA_CORE is
   set before it is first included. */
#define LUA_CORE

/* The libraries first: they include <stdio.h>, which must come before ldebug.h
   defines its getline() macro. */
#include "lauxlib.c"
#include "lbaselib.c"
#include "lmathlib.c"
#include "lstrlib.c"
#include "ltablib.c"
#include "lapi.c"
#include "lcode.c"
#include "ldebug.c"
#include "ldo.c"
#include "ldump.c"
#include "lfunc.c"
#include "lgc.c"
#include "llex.c"
#include "lmem.c"
#include "lobject.c"
#include "lopcodes.c"
#include "lparser.c"
#include "lstate.c"
#include "lstring.c"
#include "ltable.c"
#include "ltm.c"
#include "lundump.c"
#include "lvm.c"
#include "lzio.c"
