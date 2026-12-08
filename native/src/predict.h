#pragma once

// 0.12.0: the prediction overlay. While the player speaks, a small tree beside the subtitle line shows
// what may come next: the syllables or words that continue what has been heard so far, a few steps
// ahead, and the spell (shout, power) each finished phrase casts. Drawn by page/overlay.html, a
// second, click-through view on Magelight UI or Prisma UI (page.cpp); nothing without either host.
//
// Its settings live in Data/SKSE/Plugins/VoiceCasting/Predictor.json and are edited on a settings
// page of Voice Casting's own ("Spell Prediction", on the MCM's Add-ons page and the web page's
// Add-ons tab), served through the add-on page interface, so no script is involved. The same goes
// for "Chosen Shouts and Powers" (api::set_chosen, set_chosen_only).
#include "listen.h"

namespace predict
{
	// kDataLoaded: read Predictor.json, add both settings pages
	void on_data_loaded();

	// what is listened for (hearing::spoken(), as publish() leaves it) and the API's modifier words,
	// which may come before a phrase; main thread
	void set_vocabulary(std::vector<hearing::Spoken> a_spoken, std::vector<std::string> a_modifiers);

	// 0.12.2: the API's recitations and how much of each has been read; sent to the overlay when it
	// changed (listen's tick thread, every quarter second; any thread)
	void recitations();

	// the recogniser's running guess (any thread), and the phrase's end (key "" when nothing matched)
	void guess(const std::string& a_text);
	void heard(const std::string& a_text, const std::string& a_key);

	// cast mode on, and whether the microphone is held shut (paused game, another window); any thread
	void state(bool a_listening, bool a_paused);

	// the overlay view (re)loaded: send it everything (game thread)
	void resend();

	// 0.16.0: the opener, a command phrase of Voice Casting's own (registered while the overlay and
	// the opener are on): said, the overlay shows what can be said for a while. Any thread.
	inline constexpr const char* kOpenerId = "vc_opener";
	void reveal();

	// 0.17.0: a phrase stopped part way, waiting a_seconds to be finished: shown as said so far
	void sit(const std::string& a_text, float a_seconds);

	// the settings and the tree's phrases as one message (the web page's placing mode)
	nlohmann::json placing_message();

	// the web page dragged the overlay: new position as fractions of the screen
	void placed(double a_x, double a_y);

	// the chosen shouts and powers, for the web page's Shouts and Powers tab ("vc_chosen")
	nlohmann::json chosen_message();
}
