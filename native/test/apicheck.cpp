// Compiles the public header on its own, as a submod would, and checks the layout promise: the
// table starts with its size and version, and VC_API_HAS tells an older (shorter) table from a
// newer one. Run after any change to include/VoiceCastingAPI.h; it must never need editing for a
// function that already exists.
#include "../include/VoiceCastingAPI.h"

#include <cstdio>
#include <cstring>

using namespace VoiceCastingAPI;

// the places of the first published functions (0.9.3, x64): these numbers may never change
static_assert(offsetof(IVoiceCasting, size) == 0);
static_assert(offsetof(IVoiceCasting, version) == 4);
static_assert(offsetof(IVoiceCasting, AddHook) == 8);
static_assert(offsetof(IVoiceCasting, RemoveHook) == 16);
static_assert(offsetof(IVoiceCasting, GetFloat) == 24);
static_assert(offsetof(IVoiceCasting, SetForm) == 80);
static_assert(offsetof(IVoiceCasting, Deregister) == 88);
static_assert(offsetof(IVoiceCasting, SetIncantation) == 120);
static_assert(offsetof(IVoiceCasting, RegisterModifier) == 128);
static_assert(offsetof(IVoiceCasting, SetWaitForPhraseEnd) == 160);
static_assert(offsetof(IVoiceCasting, RegisterRecitation) == 168);
static_assert(offsetof(IVoiceCasting, GetRecitationIdleSeconds) == 224);
static_assert(offsetof(IVoiceCasting, Cast) == 232);
static_assert(offsetof(IVoiceCasting, StopBurst) == 240);
static_assert(offsetof(IVoiceCasting, IsListening) == 248);
static_assert(offsetof(IVoiceCasting, Query) == 256);
// added in 0.9.6
static_assert(offsetof(IVoiceCasting, AddMenuPage) == 264);
static_assert(offsetof(IVoiceCasting, RemoveMenuPage) == 272);
static_assert(offsetof(IVoiceCasting, MenuOption) == 280);
static_assert(offsetof(IVoiceCasting, Show) == 288);
// added in 0.10.0
static_assert(offsetof(IVoiceCasting, SetModifierHold) == 296);
static_assert(sizeof(IVoiceCasting) >= 304);

static bool cast_stub(RE::SpellItem*, const char*)
{
	return true;
}

int main()
{
	IVoiceCasting full{};
	full.size = sizeof(IVoiceCasting);
	full.version = kVersion;
	full.Cast = cast_stub;

	// a DLL from before Cast existed: its table ends earlier
	IVoiceCasting older = full;
	older.size = static_cast<std::uint32_t>(offsetof(IVoiceCasting, Cast));

	int failed = 0;
	const auto check = [&](bool a_ok, const char* a_what) {
		std::printf("%s %s\n", a_ok ? "ok  " : "FAIL", a_what);
		failed += a_ok ? 0 : 1;
	};
	check(VC_API_HAS(&full, Cast), "a function the table has is found");
	check(!VC_API_HAS(&older, Cast), "a function past an older table's end is not");
	check(!VC_API_HAS(&full, Query), "a function left null is not");
	check(!VC_API_HAS(static_cast<IVoiceCasting*>(nullptr), Cast), "no table, no function");
	check(std::strcmp(Event::kPreCast, "precast") == 0 && std::strcmp(Value::kMagnitude, "magnitude") == 0, "names are plain strings");
	std::printf("%s\n", failed ? "layout check FAILED" : "layout check passed");
	return failed;
}
