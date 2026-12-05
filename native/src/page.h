#pragma once

// 0.11.0: Voice Casting's settings as a web page, alongside the MCM (which stays). Optional: it runs on
// Magelight UI when that is installed, else on Prisma UI, else not at all. Risa's All In One Menu lists
// it when installed; Data/SKSE/Plugins/VoiceCasting/Page.json can pick the host and a hotkey.
//
// The page talks to Papyrus (VC_Page.psc), which owns the settings and bindings: what the page asks is
// sent as the mod event "VoiceCasting_Page", and Papyrus answers through PageEvent / PageList. The
// add-ons' pages are served here directly (api::menu_build / menu_change).
namespace page
{
	void on_post_load();       // Risa registration
	void on_post_post_load();  // find the hosts
	void on_data_loaded();     // create the view, the hotkey

	void open();   // any thread
	void close();  // any thread
	bool is_open();

	// from Papyrus: one message ("message", "bind", ...) or one list ("settings", "grimoire", ...)
	void event(const std::string& a_kind, const std::string& a_text);
	void list(const std::string& a_kind, const std::vector<std::string>& a_lines);
	// 0.11.3: any message (training's "train" state); any thread
	void send(nlohmann::json a_message);
	// 0.12.0, the prediction overlay (predict.cpp): a second, click-through view over the game, drawn
	// by overlay.html. Any thread.
	bool has_host();                         // Magelight UI or Prisma UI answered
	void overlay(nlohmann::json a_message);  // to overlay.html's window.vcOverlay
	void overlay_wanted(bool a_on);          // shown at all (the setting); hidden anyway while the page is open
	void runes_wanted(bool a_on);            // 0.13.0: the spell runes (runes.cpp) want the view too
	// opens the page in its placing mode (drag the overlay, Done). False when the menus are open: it
	// opens once they close.
	bool place_overlay();
	// the fields of a request the page sent (the mod event's numArg)
	std::vector<std::string> args(std::int32_t a_request);
}
