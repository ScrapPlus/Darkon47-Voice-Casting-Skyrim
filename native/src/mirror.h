#pragma once

// 0.15.0: an MCM Helper mod's settings on Voice Casting's Add-ons page (VoiceCastingApi.AddMcmHelperPage)
namespace mirror
{
	// pages for a_mod's MCM Helper config (one per MCM page); false when none could be added
	bool add(const std::string& a_owner, const std::string& a_title, const std::string& a_mod);
}
