// SPDX-License-Identifier: MIT
//
// oom.cpp: a core whose operator new fails ends the program through the
// caller's "not enough memory" exit instead of SIGABRT (docs/design.md §2 "Large
// ROMs and memory").  The player passes frog_player_nomem (exit status
// FROG_EXIT_NOMEM, "Not enough memory to load this game"); frogbench.c
// (headless bench, linked with this file too) its own exit 5.
//
// The players' allocator (nommu_new.cpp) throws std::bad_alloc; the C++
// cores are built with -fno-exceptions, so nothing catches it and
// __cxa_throw calls std::terminate with the exception current.  The
// handler rethrows it to see its type: bad_alloc goes to the caller's
// function (it must not return), anything else to abort() as the default
// handler would (the fault path then reports a crash).
#include <cstdlib>
#include <exception>
#include <new>

extern "C" void frog_mark(const char *fmt, ...);

static void (*frog_nomem_exit)(void);

static void frog_terminate(void)
{
	try {
		throw;
	} catch (const std::bad_alloc &) {
		frog_mark("bad_alloc in the core");
		if (frog_nomem_exit)
			frog_nomem_exit();
	} catch (...) {
	}
	std::abort();
}

extern "C" void frog_oom_install(void (*nomem)(void))
{
	frog_nomem_exit = nomem;
	std::set_terminate(frog_terminate);
}
