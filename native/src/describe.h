#pragma once

// Adds "Incantation: Ka Dibi" to a spell's description wherever the game writes one (the magic menu's
// item card and the general describe-this-item text).
namespace describe
{
	void on_data_loaded();  // maps every spell effect to its spell
	void install();         // hooks the two description visitors
	void set_enabled(bool a_enabled);
	bool hooked();
}
