#include "mirror.h"

#include "api.h"

// 0.15.0: an MCM Helper mod's settings, shown on Voice Casting's Add-ons page.
//
// A Papyrus add-on (Wanton Words, Silenced, ...) calls VoiceCastingApi.AddMcmHelperPage once per
// load. Its MCM Helper config (Data/MCM/Config/<mod>/config.json) becomes one Add-ons page for each
// of its MCM pages, with the values MCM Helper keeps (its settings.ini defaults, then the player's
// Data/MCM/Settings/<mod>.ini). A change goes to MCM Helper through its own Papyrus setters (so its
// store and ini stay right), and the mod hears of it as the "VoiceCasting_McmChange" mod event,
// strArg "<mod>|<setting id>".

namespace mirror
{
	namespace
	{
		using json = nlohmann::json;

		struct Page
		{
			std::string       mod;
			std::vector<json> left, right;
		};

		std::mutex                                                     g_lock;
		std::vector<std::unique_ptr<Page>>                             g_pages;  // kept for good: a page's hook holds one
		std::map<std::string, std::map<std::string, std::string>>      g_values;  // mod -> setting id -> value
		std::set<std::string>                                          g_added;   // mods whose pages are up

		std::string trim(std::string a_text)
		{
			const auto first = a_text.find_first_not_of(" \t\r\n");
			if (first == std::string::npos) {
				return {};
			}
			const auto last = a_text.find_last_not_of(" \t\r\n");
			return a_text.substr(first, last - first + 1);
		}

		std::string lower(std::string a_text)
		{
			std::ranges::transform(a_text, a_text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return a_text;
		}

		// an ini's values as MCM Helper ids ("bKey:Section")
		void read_ini(const std::filesystem::path& a_path, std::map<std::string, std::string>& a_out)
		{
			std::ifstream in(a_path);
			if (!in) {
				return;
			}
			std::string line, section;
			while (std::getline(in, line)) {
				line = trim(line);
				if (line.empty() || line[0] == ';' || line[0] == '#') {
					continue;
				}
				if (line.front() == '[') {
					const auto end = line.find(']');
					section = trim(line.substr(1, end == std::string::npos ? std::string::npos : end - 1));
					continue;
				}
				const auto eq = line.find('=');
				if (eq == std::string::npos || section.empty()) {
					continue;
				}
				a_out[trim(line.substr(0, eq)) + ":" + section] = trim(line.substr(eq + 1));
			}
		}

		std::string value_of(const std::string& a_mod, const std::string& a_id)
		{
			std::scoped_lock lock(g_lock);
			const auto       mod = g_values.find(a_mod);
			if (mod == g_values.end()) {
				return {};
			}
			const auto it = mod->second.find(a_id);
			return it == mod->second.end() ? std::string{} : it->second;
		}

		std::string flag(const std::string& a_value)
		{
			const auto v = lower(trim(a_value));
			return v == "1" || v == "true" ? "1" : "0";
		}

		std::string number(const json& a_value, const char* a_fallback)
		{
			if (a_value.is_number_integer()) {
				return std::to_string(a_value.get<std::int64_t>());
			}
			if (a_value.is_number()) {
				return std::format("{:g}", a_value.get<double>());
			}
			return a_fallback;
		}

		std::string text(const json& a_entry, const char* a_key)
		{
			const auto it = a_entry.find(a_key);
			return it != a_entry.end() && it->is_string() ? it->get<std::string>() : std::string{};
		}

		// "$Foo" translation keys have no translation here: shown without the $
		std::string label(const json& a_entry)
		{
			auto t = text(a_entry, "text");
			if (!t.empty() && t[0] == '$') {
				t.erase(0, 1);
			}
			return t;
		}

		void row(VoiceCastingAPI::Context* a_page, const Page& a_data, const json& a_entry)
		{
			const auto type = text(a_entry, "type");
			const auto id = text(a_entry, "id");
			const auto help = text(a_entry, "help");
			const json options = a_entry.value("valueOptions", json::object());
			if (type == "header") {
				api::menu_option(a_page, { "header", id.empty() ? "h" : id, label(a_entry) });
			} else if (type == "empty") {
				api::menu_option(a_page, { "empty", "e", "" });
			} else if (type == "text") {
				api::menu_option(a_page, { "info", id.empty() ? "t" : id, label(a_entry), text(options, "value"), {}, help });
			} else if (id.empty()) {
				return;
			} else if (type == "toggle") {
				api::menu_option(a_page, { "toggle", id, label(a_entry), flag(value_of(a_data.mod, id)), {}, help });
			} else if (type == "slider") {
				const auto extra = std::format("{},{},{},{}", number(options.value("min", json{}), "0"), number(options.value("max", json{}), "1"),
					number(options.value("step", json{}), "1"), text(options, "formatString").empty() ? std::string("{0}") : text(options, "formatString"));
				api::menu_option(a_page, { "slider", id, label(a_entry), value_of(a_data.mod, id), extra, help });
			} else if (type == "stepper" || type == "enum" || type == "menu") {
				std::string extra;
				for (const auto& o : options.value("options", json::array())) {
					if (o.is_string()) {
						extra += (extra.empty() ? "" : "|") + o.get<std::string>();
					}
				}
				api::menu_option(a_page, { "menu", id, label(a_entry), value_of(a_data.mod, id), extra, help });
			} else if (type == "input") {
				api::menu_option(a_page, { "input", id, label(a_entry), value_of(a_data.mod, id), {}, help });
			} else if (type == "color") {
				api::menu_option(a_page, { "color", id, label(a_entry), value_of(a_data.mod, id), {}, help });
			}
		}

		// to MCM Helper's store (its Papyrus setters), then the mod's event
		void tell(const std::string& a_mod, const std::string& a_id, const std::string& a_value, const json& a_options)
		{
			if (!REX::W32::GetModuleHandleW(L"MCMHelper.dll")) {
				logs::warn("mirror: MCM Helper isn't loaded; {} {} not saved", a_mod, a_id);
				return;
			}
			const bool menuText = a_options.value("sourceType", std::string{}) == "ModSettingString";
			SKSE::GetTaskInterface()->AddTask([a_mod, a_id, a_value, menuText] {
				auto* machine = RE::BSScript::Internal::VirtualMachine::GetSingleton();
				if (!machine) {
					return;
				}
				RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> nobody;
				RE::BSScript::IFunctionArguments*                        arguments = nullptr;
				const char*                                              function = nullptr;
				const RE::BSFixedString                                  mod(a_mod), id(a_id);
				switch (std::tolower(static_cast<unsigned char>(a_id.front()))) {
				case 'b':
					function = "SetModSettingBool";
					arguments = RE::MakeFunctionArguments(RE::BSFixedString(mod), RE::BSFixedString(id), a_value == "1");
					break;
				case 'i':
					function = "SetModSettingInt";
					arguments = RE::MakeFunctionArguments(RE::BSFixedString(mod), RE::BSFixedString(id), static_cast<std::int32_t>(std::strtol(a_value.c_str(), nullptr, 10)));
					break;
				case 'f':
					function = "SetModSettingFloat";
					arguments = RE::MakeFunctionArguments(RE::BSFixedString(mod), RE::BSFixedString(id), static_cast<float>(std::strtod(a_value.c_str(), nullptr)));
					break;
				case 's':
					function = "SetModSettingString";
					arguments = RE::MakeFunctionArguments(RE::BSFixedString(mod), RE::BSFixedString(id), RE::BSFixedString(a_value));
					break;
				default:
					(void)menuText;
					return;
				}
				machine->DispatchStaticCall("MCM", function, arguments, nobody);
				// after MCM Helper has it (the calls run in order), the mod hears of it
				SKSE::GetTaskInterface()->AddTask([a_mod, a_id] { api::send_event("VoiceCasting_McmChange", a_mod + "|" + a_id, 0.0f, nullptr); });
			});
		}

		void hook(VoiceCastingAPI::Context* a_context, void* a_user)
		{
			auto* data = static_cast<Page*>(a_user);
			if (!data) {
				return;
			}
			const auto action = a_context->text("action");
			if (action == "build") {
				for (const auto& e : data->left) {
					row(a_context, *data, e);
				}
				if (!data->right.empty()) {
					api::menu_option(a_context, { "column", "col", "" });
					for (const auto& e : data->right) {
						row(a_context, *data, e);
					}
				}
				return;
			}
			if (action != "change") {
				return;
			}
			const auto id = a_context->text("option");
			auto       value = a_context->text("value");
			json       entry;
			for (const auto* list : { &data->left, &data->right }) {
				for (const auto& e : *list) {
					if (text(e, "id") == id) {
						entry = e;
					}
				}
			}
			if (entry.is_null() || id.empty()) {
				return;
			}
			const json options = entry.value("valueOptions", json::object());
			// a menu of a string setting keeps the option's text, not its number
			if ((text(entry, "type") == "menu" || text(entry, "type") == "enum") && options.value("sourceType", std::string{}) == "ModSettingString") {
				const auto list = options.value("options", json::array());
				const auto at = std::strtol(value.c_str(), nullptr, 10);
				if (at >= 0 && at < static_cast<long>(list.size()) && list[at].is_string()) {
					value = list[at].get<std::string>();
				}
			}
			{
				std::scoped_lock lock(g_lock);
				g_values[data->mod][id] = value;
			}
			tell(data->mod, id, value, options);
		}
	}

	bool add(const std::string& a_owner, const std::string& a_title, const std::string& a_mod)
	{
		if (a_mod.empty() || a_mod.find_first_of("/\\.") != std::string::npos) {
			return false;
		}
		const std::filesystem::path config = std::filesystem::path("Data/MCM/Config") / a_mod / "config.json";
		json                        j;
		try {
			std::ifstream in(config);
			if (!in) {
				logs::warn("mirror: {} not found", config.string());
				return false;
			}
			j = json::parse(in, nullptr, true, true);
		} catch (const std::exception& e) {
			logs::warn("mirror: {} could not be read ({})", config.string(), e.what());
			return false;
		}
		{
			std::map<std::string, std::string> values;
			read_ini(std::filesystem::path("Data/MCM/Config") / a_mod / "settings.ini", values);
			read_ini(std::filesystem::path("Data/MCM/Settings") / (a_mod + ".ini"), values);
			std::scoped_lock lock(g_lock);
			auto&            kept = g_values[a_mod];
			for (auto& [id, v] : values) {
				kept.try_emplace(id, v);  // what was changed here this session stays
			}
		}
		{
			std::scoped_lock lock(g_lock);
			if (!g_added.insert(a_mod).second) {
				return true;  // again after a load: the pages are there, the values read afresh
			}
		}
		std::vector<std::pair<std::string, json>> pages;
		if (j.contains("pages") && j["pages"].is_array()) {
			for (const auto& p : j["pages"]) {
				pages.emplace_back(label({ { "text", p.value("pageDisplayName", std::string{}) } }), p.value("content", json::array()));
			}
		} else if (j.contains("content")) {
			pages.emplace_back(std::string{}, j["content"]);
		}
		const auto title = a_title.empty() ? j.value("displayName", a_mod) : a_title;
		bool       any = false;
		for (const auto& [name, content] : pages) {
			auto data = std::make_unique<Page>();
			data->mod = a_mod;
			std::vector<std::pair<int, json>> entries;
			for (const auto& e : content) {
				if (e.is_object()) {
					entries.emplace_back(e.value("position", 0), e);
				}
			}
			std::ranges::stable_sort(entries, {}, &std::pair<int, json>::first);
			for (auto& [pos, e] : entries) {
				(pos % 2 == 0 ? data->left : data->right).push_back(std::move(e));
			}
			const auto pageTitle = pages.size() > 1 && !name.empty() ? title + ": " + name : title;
			auto*      user = data.get();
			{
				std::scoped_lock lock(g_lock);
				g_pages.push_back(std::move(data));
			}
			any = api::add_menu_page(a_owner, pageTitle, &hook, user) || any;
		}
		return any;
	}
}
