#include "page.h"

#include "api.h"
#include "predict.h"
#include "runes.h"
#include "train.h"

#include <condition_variable>
#include <deque>
#include <functional>

#include "MagelightUI_API.h"
#include "PrismaUI_API.h"
#include "RisaMenuIntegrationAPI.h"

#undef GetObject

namespace page
{
	namespace
	{
		using json = nlohmann::json;

		constexpr auto kListener = "vcAction";   // the page calls window.vcAction(json)
		constexpr auto kReceiver = "vcReceive";  // we call window.vcReceive(json)
		constexpr auto kOverlayReceiver = "vcOverlay";  // 0.12.0: the overlay's window.vcOverlay(json)
		constexpr auto kSettingsFile = "Data/SKSE/Plugins/VoiceCasting/Page.json";

		enum class Host { None, Magelight, Prisma };

		// ---- Page.json: {"host": "auto" | "magelight" | "prisma" | "off", "menuKey": 0, "pause": "risa" | "on" | "off"} ----
		struct Settings
		{
			std::string   host = "auto";
			std::uint32_t menuKey = 0;  // DirectX scan code, 0 = none
			std::string   pause = "risa";  // 0.12.1: pause the game while the page is open
		};

		std::string lower(std::string a_text)
		{
			std::ranges::transform(a_text, a_text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return a_text;
		}

		Settings read_settings()
		{
			Settings s;
			std::ifstream in(kSettingsFile);
			if (!in) {
				return s;
			}
			try {
				const auto j = json::parse(in, nullptr, true, true);
				s.host = j.value("host", s.host);
				s.menuKey = j.value("menuKey", 0u);
				if (const auto it = j.find("pause"); it != j.end()) {
					s.pause = it->is_boolean() ? (it->get<bool>() ? "on" : "off") : it->get<std::string>();
				}
			} catch (const std::exception& e) {
				logs::warn("page: {} could not be read ({}); using the defaults", kSettingsFile, e.what());
			}
			s.host = lower(s.host);
			s.pause = lower(s.pause);
			return s;
		}


		Settings g_settings;
		Host     g_host = Host::None;

		const MAGELIGHT_API::MagelightApi1* g_magelight = nullptr;
		const MAGELIGHT_API::MagelightApi3* g_magelight3 = nullptr;  // 0.12.1: EnterUIModeEx (pause), when the host has it
		PRISMA_UI_API::IVPrismaUI1*         g_prisma = nullptr;
		std::uint64_t                       g_view = 0;
		std::atomic<bool>                   g_ready{ false };
		std::atomic<bool>                   g_open{ false };
		std::atomic<bool>                   g_risaOwnsHotkey{ false };
		// 0.12.0: the prediction overlay's view (click-through, never focused)
		std::uint64_t                       g_overlay = 0;
		std::atomic<bool>                   g_overlayReady{ false };
		std::atomic<bool>                   g_overlayWanted{ false };
		std::atomic<bool>                   g_runesWanted{ false };  // 0.13.0: the spell runes share the view
		std::atomic<bool>                   g_placePending{ false };

		// "risa" follows Risa's All In One Menu's "Pause when open" (read at every opening, so a change
		// there applies at once): its saved settings first, then its shipped defaults; no Risa = no pause.
		bool should_pause()
		{
			if (g_settings.pause == "on") {
				return true;
			}
			if (g_settings.pause != "risa") {
				return false;
			}
			for (const auto* file : { "Data/SKSE/Plugins/RisaAllInOneMenu/Settings/RisaAllInOneMenu_RisaUI.json",
					 "Data/SKSE/Plugins/RisaAllInOneMenu/Defaults/RisaAllInOneMenu_RisaUI.json" }) {
				std::ifstream in(file);
				if (!in) {
					continue;
				}
				try {
					const auto j = json::parse(in, nullptr, true, true);
					if (const auto it = j.find("pauseWhenOpen"); it != j.end() && it->is_boolean()) {
						return it->get<bool>();
					}
				} catch (const std::exception& e) {
					logs::warn("page: {} could not be read ({})", file, e.what());
				}
			}
			return false;
		}

		// ---- posting to the game thread from the hosts' callbacks ----
		// Magelight calls listeners mid-frame on its render thread, where SKSE's AddTask must not be
		// called; a thread of our own hands the work over instead (the same for Prisma, to be safe).
		std::mutex                          g_postLock;
		std::condition_variable             g_postWake;
		std::deque<std::function<void()>>   g_posts;
		std::once_flag                      g_postStarted;

		void post(std::function<void()> a_task)
		{
			std::call_once(g_postStarted, [] {
				std::thread([] {
					for (;;) {
						std::function<void()> task;
						{
							std::unique_lock lock(g_postLock);
							g_postWake.wait(lock, [] { return !g_posts.empty(); });
							task = std::move(g_posts.front());
							g_posts.pop_front();
						}
						SKSE::GetTaskInterface()->AddTask(std::move(task));
					}
				}).detach();
			});
			{
				std::scoped_lock lock(g_postLock);
				g_posts.push_back(std::move(a_task));
			}
			g_postWake.notify_one();
		}

		// game thread
		void call_page(const json& a_message)
		{
			const auto kind = a_message.value("kind", std::string{});
			if (!g_view || !g_ready) {
				logs::info("page: \"{}\" not sent: the page has not loaded yet", kind);
				return;
			}
			const auto text = a_message.dump(-1, ' ', false, json::error_handler_t::replace);
			if (g_host == Host::Magelight) {
				// Magelight's InteropCall goes to window.magelight.on subscribers, not to window.vcReceive;
				// calling the function ourselves works the same on every host version. The message goes in as
				// a JS string literal (JSON of the text, ASCII only, so no line separators break the script).
				const auto literal = json(text).dump(-1, ' ', true, json::error_handler_t::replace);
				const auto script = std::format("window.{0}&&window.{0}({1});", kReceiver, literal);
				g_magelight->InvokeJS(g_view, script.c_str());
			} else if (g_host == Host::Prisma) {
				g_prisma->InteropCall(g_view, kReceiver, text.c_str());
			}
			if (kind != "bind" && kind != "message") {
				logs::info("page: sent \"{}\" ({} bytes)", kind, text.size());
			}
		}

		// game thread: to the overlay view, the same way as to the page
		void call_overlay(const json& a_message)
		{
			if (!g_overlay || !g_overlayReady) {
				return;  // predict::resend() sends everything once it has loaded
			}
			const auto text = a_message.dump(-1, ' ', false, json::error_handler_t::replace);
			if (g_host == Host::Magelight) {
				const auto literal = json(text).dump(-1, ' ', true, json::error_handler_t::replace);
				const auto script = std::format("window.{0}&&window.{0}({1});", kOverlayReceiver, literal);
				g_magelight->InvokeJS(g_overlay, script.c_str());
			} else if (g_host == Host::Prisma) {
				g_prisma->InteropCall(g_overlay, kOverlayReceiver, text.c_str());
			}
		}

		// game thread: shown while the setting is on and the page is closed (the page has its own copy to drag)
		void show_overlay()
		{
			if (!g_overlay) {
				return;
			}
			const bool show = (g_overlayWanted || g_runesWanted) && !g_open;
			if (g_host == Host::Magelight) {
				g_magelight->ShowView(g_overlay, show);
			} else if (g_host == Host::Prisma) {
				if (show) {
					g_prisma->Show(g_overlay);
				} else {
					g_prisma->Hide(g_overlay);
				}
			}
		}

		// ---- to Papyrus: one request per mod event, its fields kept here (VoiceCastingNative.PageArg) ----
		std::mutex                                            g_argLock;
		std::map<std::int32_t, std::vector<std::string>>      g_args;
		std::int32_t                                          g_nextRequest = 1;

		void to_papyrus(const std::string& a_action, std::vector<std::string> a_args)
		{
			std::int32_t id;
			{
				std::scoped_lock lock(g_argLock);
				id = g_nextRequest++;
				g_args[id] = std::move(a_args);
				while (g_args.size() > 64) {
					g_args.erase(g_args.begin());
				}
			}
			SKSE::ModCallbackEvent event{ "VoiceCasting_Page", a_action.c_str(), static_cast<float>(id), nullptr };
			SKSE::GetModCallbackEventSource()->SendEvent(&event);
		}

		// ---- the add-ons' pages, served here ----
		void send_addon(std::int32_t a_page, const std::string& a_message = {})
		{
			const auto titles = api::menu_pages();
			json       out{ { "kind", "vc_addons" }, { "pages", titles }, { "page", a_page }, { "message", a_message } };
			json       rows = json::array();
			if (a_page >= 0 && a_page < static_cast<std::int32_t>(titles.size())) {
				for (const auto& o : api::menu_build(a_page)) {
					rows.push_back({ { "type", o.type }, { "label", o.label }, { "value", o.value }, { "extra", o.extra }, { "help", o.help } });
				}
			}
			out["rows"] = std::move(rows);
			call_page(out);
		}

		std::string lowercase(std::string a_text)
		{
			std::ranges::transform(a_text, a_text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return a_text;
		}

		std::string as_text(const json& a_value)
		{
			if (a_value.is_string()) {
				return a_value.get<std::string>();
			}
			if (a_value.is_boolean()) {
				return a_value.get<bool>() ? "1" : "0";
			}
			if (a_value.is_number_integer()) {
				return std::to_string(a_value.get<std::int64_t>());
			}
			if (a_value.is_number()) {
				return std::format("{}", a_value.get<double>());
			}
			return {};
		}

		// game thread
		void handle(const std::string& a_text)
		{
			json j;
			try {
				j = json::parse(a_text);
			} catch (...) {
				return;
			}
			const auto action = j.value("a", std::string{});
			if (action == "log") {
				// the page's own report (what it received, a script error)
				logs::info("page says: {}", j.value("text", std::string{}));
				return;
			}
			if (action != "addon") {
				logs::info("page asks: {}", action);
			}
			if (action == "close") {
				close();
			} else if (action == "predict") {
				// 0.12.0: the overlay's placing mode
				if (j.value("do", std::string{}) == "placed") {
					predict::placed(j.value("x", 0.34), j.value("y", 0.66));
				} else {
					call_page(predict::placing_message());
				}
			} else if (action == "chosen" || action == "chosenonly") {
				// 0.12.0: chosen shouts and powers, from the Shouts and Powers tab
				const bool on = j.value("on", false);
				if (action == "chosen") {
					api::set_chosen(j.value("key", std::string{}), on);
				} else {
					api::set_chosen_only(j.value("group", std::string{}), on);
				}
				call_page(predict::chosen_message());
			} else if (action == "train") {
				// 0.11.3: voice training, served here (train.cpp)
				const auto what = j.value("do", std::string{});
				if (what == "start") {
					const auto reply = training::start(j.value("mode", std::string("all")), j.value("reps", 2), j.value("adapt", true), true, j.value("key", std::string{}),
						j.value("text", std::string{}));
					if (!reply.empty()) {
						call_page({ { "kind", "vc_message" }, { "text", reply } });
					}
				} else if (what == "next") {
					training::next();
				} else if (what == "again") {
					training::again();
				} else if (what == "stop") {
					training::stop();
				} else {
					training::push();
				}
			} else if (action == "addon") {
				const auto pageIndex = j.value("page", 0);
				if (j.contains("option")) {
					const auto reply = api::menu_change(pageIndex, j.value("option", 0), as_text(j.value("value", json{})));
					send_addon(pageIndex, reply);
				} else {
					send_addon(pageIndex);
				}
			} else if (!action.empty()) {
				// everything else is Papyrus's: settings, the Grimoire, binding
				std::vector<std::string> args;
				for (const auto& v : j.value("args", json::array())) {
					args.push_back(as_text(v));
				}
				to_papyrus(action, std::move(args));
			}
		}

		void on_action(const char* a_argument)
		{
			std::string text = a_argument ? a_argument : "";
			if (text.size() > (1u << 20)) {  // a recitation's whole text can come this way
				return;
			}
			post([text] { handle(text); });
		}

		void overlay_loaded(const char* a_host)
		{
			g_overlayReady = true;
			logs::info("page: overlay ready ({})", a_host);
			show_overlay();
			predict::resend();
			runes::resend();
		}

		void on_magelight_dom_ready(MAGELIGHT_API::ViewId a_view)
		{
			post([a_view] {
				if (g_overlay && a_view == g_overlay) {
					g_magelight->RegisterJSListener(g_overlay, kListener, &on_action);
					overlay_loaded("Magelight UI");
					return;
				}
				if (a_view != g_view) {
					return;
				}
				g_magelight->RegisterJSListener(g_view, kListener, &on_action);
				g_ready = true;
				logs::info("page: ready (Magelight UI)");
			});
		}

		void on_prisma_dom_ready(PrismaView a_view)
		{
			post([a_view] {
				if (g_overlay && a_view == g_overlay) {
					g_prisma->RegisterJSListener(g_overlay, kListener, &on_action);
					overlay_loaded("Prisma UI");
					return;
				}
				if (a_view != g_view) {
					return;
				}
				g_prisma->RegisterJSListener(g_view, kListener, &on_action);
				g_ready = true;
				logs::info("page: ready (Prisma UI)");
			});
		}

		// Escape, the toggle key, a load: Magelight left UI mode (game thread)
		void on_magelight_exit(MAGELIGHT_API::ViewId a_view)
		{
			if (a_view != g_view || !g_open) {
				return;
			}
			g_open = false;
			g_magelight->ShowView(g_view, false);
			show_overlay();
			training::stop();
			to_papyrus("closed", {});
		}

		std::string data_path(const char* a_relative)
		{
			wchar_t cwd[MAX_PATH]{};
			const DWORD length = ::GetCurrentDirectoryW(MAX_PATH, cwd);
			if (!length || length >= MAX_PATH) {
				return {};
			}
			std::filesystem::path full(std::wstring(cwd, length));
			full /= a_relative;
			const auto u8 = full.u8string();
			return std::string(u8.begin(), u8.end());
		}

		// ---- Risa's All In One Menu ----
		namespace R = RisaMenuIntegrationAPI;

		bool risa_open(void*)
		{
			open();
			return g_host != Host::None;
		}
		void risa_close(void*) { close(); }
		bool risa_is_open(void*) { return g_open; }
		void risa_hotkey(void*, bool a_enabled) { g_risaOwnsHotkey = !a_enabled; }

		// ---- the optional hotkey ----
		class InputSink : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				if (g_settings.menuKey == 0 || g_risaOwnsHotkey) {
					return RE::BSEventNotifyControl::kContinue;
				}
				for (auto* e = a_event ? *a_event : nullptr; e; e = e->next) {
					auto* button = e->AsButtonEvent();
					if (!button || button->GetDevice() != RE::INPUT_DEVICE::kKeyboard || !button->IsDown() || button->GetIDCode() != g_settings.menuKey) {
						continue;
					}
					if (g_open) {
						close();
					} else if (auto* ui = RE::UI::GetSingleton(); ui && !ui->GameIsPaused() && !ui->IsMenuOpen(RE::Console::MENU_NAME)) {
						open();
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void on_post_load()
	{
		g_settings = read_settings();
		if (g_settings.host == "off") {
			return;
		}
		auto* module = ::GetModuleHandleW(L"RisaAllInOneMenu.dll");
		if (!module) {
			logs::info("page: Risa's All In One Menu not installed");
			return;
		}
		const auto getInterface = reinterpret_cast<R::GetInterfaceFn>(::GetProcAddress(module, "RisaAllInOneMenu_GetIntegrationAPI"));
		const auto* risa = getInterface ? getInterface(R::kInterfaceVersion) : nullptr;
		if (!risa || !risa->RegisterMenu) {
			logs::warn("page: Risa's All In One Menu has no integration API");
			return;
		}
		static std::string hotkey = g_settings.menuKey ? std::format("DirectX key {} (Page.json)", g_settings.menuKey) : "None (menuKey in Page.json)";
		R::MenuRegistrationV1 reg{};
		reg.menuId = "Darkon47.VoiceCasting";
		reg.displayName = "Voice Casting";
		reg.iconCodepoint = 0xf130;  // fa-microphone
		reg.nativeHotkeyLabel = hotkey.c_str();
		reg.OpenMenu = &risa_open;
		reg.CloseMenu = &risa_close;
		reg.IsMenuOpen = &risa_is_open;
		reg.SetHotkeyEnabled = &risa_hotkey;
		logs::info("page: Risa's All In One Menu registration {}", static_cast<std::uint32_t>(risa->RegisterMenu(&reg)));
	}

	void on_post_post_load()
	{
		if (g_settings.host == "off") {
			logs::info("page: switched off in Page.json");
			return;
		}
		// v3 starts with v1's members, so it serves as both; older hosts fall back to v1 (no pausing)
		const auto* magelight3 = MAGELIGHT_API::RequestApi3();
		const auto* magelight = magelight3 ? reinterpret_cast<const MAGELIGHT_API::MagelightApi1*>(magelight3) : MAGELIGHT_API::RequestApi(MAGELIGHT_API::kApiVersion1);
		auto*       prisma = static_cast<PRISMA_UI_API::IVPrismaUI1*>(PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1));
		const bool  wantPrisma = g_settings.host == "prisma";
		if (magelight && !(wantPrisma && prisma)) {
			g_magelight = magelight;
			g_magelight3 = magelight3;
			g_host = Host::Magelight;
		} else if (prisma) {
			g_prisma = prisma;
			g_host = Host::Prisma;
		}
		logs::info("page: {} (Magelight UI {}, Prisma UI {})", g_host == Host::Magelight ? "on Magelight UI" : g_host == Host::Prisma ? "on Prisma UI" : "no host: the MCM only",
			magelight ? magelight->hostVersion : "not installed", prisma ? "installed" : "not installed");
	}

	void on_data_loaded()
	{
		static InputSink input;
		if (auto* devices = RE::BSInputDeviceManager::GetSingleton(); devices && g_host != Host::None) {
			devices->AddEventSink(&input);
		}
		if (g_host == Host::Magelight) {
			const auto path = data_path("Data\\Magelight\\VoiceCasting\\index.html");
			g_view = g_magelight->CreateView(path.c_str(), 0, 0, 0, 0, &on_magelight_dom_ready, false, false);
			g_magelight->SetUIModeExitCallback(&on_magelight_exit);
		} else if (g_host == Host::Prisma) {
			g_view = g_prisma->CreateView("VoiceCasting/index.html", &on_prisma_dom_ready);
			if (g_view) {
				g_prisma->Hide(g_view);
			}
		}
		if (g_host != Host::None && !g_view) {
			logs::warn("page: the view could not be created");
			g_host = Host::None;
		}
		// 0.12.0: the prediction overlay, over the whole screen and click-through; overlay.html places
		// its tree itself and draws nothing until there is something to show
		if (g_host == Host::Magelight) {
			const auto path = data_path("Data\\Magelight\\VoiceCasting\\overlay.html");
			g_overlay = g_magelight->CreateView(path.c_str(), 0, 0, 0, 0, &on_magelight_dom_ready, true, false);
		} else if (g_host == Host::Prisma) {
			g_overlay = g_prisma->CreateView("VoiceCasting/overlay.html", &on_prisma_dom_ready);
			if (g_overlay) {
				g_prisma->Hide(g_overlay);
			}
		}
		if (g_host != Host::None && !g_overlay) {
			logs::warn("page: the overlay view could not be created");
		}
	}

	void open()
	{
		post([] {
			if (g_host == Host::None || !g_view) {
				RE::SendHUDMessage::ShowHUDMessage("Voice Casting: this page needs Magelight UI or Prisma UI. The MCM has every setting.");
				return;
			}
			if (g_open) {
				return;
			}
			if (g_host == Host::Magelight) {
				if (g_magelight->IsUIModeActive()) {
					return;  // another Magelight page holds the screen
				}
				g_magelight->ShowView(g_view, true);
				if (g_magelight3 && g_magelight3->EnterUIModeEx) {
					g_magelight3->EnterUIModeEx(g_view, should_pause());
				} else {
					g_magelight->EnterUIMode(g_view);
				}
			} else {
				if (g_prisma->HasAnyActiveFocus()) {
					return;
				}
				g_prisma->Show(g_view);
				if (!g_prisma->Focus(g_view, should_pause(), false)) {
					g_prisma->Hide(g_view);
					return;
				}
			}
			g_open = true;
			show_overlay();
			call_page({ { "kind", "vc_opened" } });
			call_page(predict::chosen_message());
			to_papyrus("opened", {});
		});
	}

	void close()
	{
		post([] {
			if (!g_open) {
				return;
			}
			g_open = false;
			if (g_host == Host::Magelight) {
				g_magelight->ExitUIMode();
				g_magelight->ShowView(g_view, false);
			} else if (g_host == Host::Prisma) {
				g_prisma->Unfocus(g_view);
				g_prisma->Hide(g_view);
			}
			show_overlay();
			training::stop();
			to_papyrus("closed", {});
		});
	}

	bool is_open() { return g_open; }

	bool has_host() { return g_host != Host::None; }

	void overlay(nlohmann::json a_message)
	{
		post([message = std::move(a_message)] { call_overlay(message); });
	}

	void overlay_wanted(bool a_on)
	{
		g_overlayWanted = a_on;
		post([] { show_overlay(); });
	}

	void runes_wanted(bool a_on)
	{
		g_runesWanted = a_on;
		post([] { show_overlay(); });
	}

	bool place_overlay()
	{
		auto* ui = RE::UI::GetSingleton();
		if (g_open) {
			post([] { call_page(predict::placing_message()); });
			return true;
		}
		if (ui && !ui->GameIsPaused()) {
			open();
			post([] { call_page(predict::placing_message()); });
			return true;
		}
		// asked from the MCM: once the menus close
		if (!g_placePending.exchange(true)) {
			std::thread([] {
				for (int i = 0; i < 6000; ++i) {  // ten minutes at most
					std::this_thread::sleep_for(100ms);
					auto* u = RE::UI::GetSingleton();
					if (u && !u->GameIsPaused()) {
						std::this_thread::sleep_for(300ms);
						open();
						post([] { call_page(predict::placing_message()); });
						break;
					}
				}
				g_placePending = false;
			}).detach();
		}
		return false;
	}

	void send(nlohmann::json a_message)
	{
		post([message = std::move(a_message)] { call_page(message); });
	}

	// Papyrus hands strings through the game's case-blind string table: "state" comes back as
	// "State" when another script used that spelling first, so a kind from Papyrus is lowercased
	void event(const std::string& a_kind, const std::string& a_text)
	{
		post([kind = lowercase(a_kind), text = a_text] { call_page({ { "kind", kind }, { "text", text } }); });
	}

	void list(const std::string& a_kind, const std::vector<std::string>& a_lines)
	{
		post([kind = lowercase(a_kind), lines = a_lines] { call_page({ { "kind", kind }, { "lines", lines } }); });
	}

	std::vector<std::string> args(std::int32_t a_request)
	{
		std::scoped_lock lock(g_argLock);
		const auto       it = g_args.find(a_request);
		return it == g_args.end() ? std::vector<std::string>{} : it->second;
	}
}
