#include "api.h"
#include "describe.h"
#include "incant.h"
#include "listen.h"
#include "page.h"
#include "papyrus.h"
#include "predict.h"
#include "runes.h"

namespace
{
	void on_message(SKSE::MessagingInterface::Message* a_msg)
	{
		if (a_msg->type == SKSE::MessagingInterface::kPostLoad) {
			page::on_post_load();
		}
		if (a_msg->type == SKSE::MessagingInterface::kPostPostLoad) {
			// every plugin has loaded and registered its listeners: hand out the API
			api::send_interface();
			page::on_post_post_load();
		}
		if (a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
			describe::on_data_loaded();
			describe::install();
			hearing::install_hooks();
			api::load_player_deregistrations();  // before the build, so they never show
			// every spell tome's spell has its incantation before any save loads (Papyrus adds the
			// player's own after a load)
			incant::build(incant::length_mode(), false);
			page::on_data_loaded();
			predict::on_data_loaded();  // 0.12.0: after the overlay view exists
			runes::on_data_loaded();    // 0.13.0
		}
	}
}

SKSE_PLUGIN_LOAD(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	SKSE::AllocTrampoline(64);  // 0.15.0: the runes' hit hook
	logs::info("VoiceCasting {} loaded", SKSE::GetPluginVersion().string());
	SKSE::GetPapyrusInterface()->Register(papyrus::register_functions);
	SKSE::GetMessagingInterface()->RegisterListener(on_message);
	return true;
}
