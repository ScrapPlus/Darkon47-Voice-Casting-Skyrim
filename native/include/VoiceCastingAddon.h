#pragma once

// What Voice Casting's two add-ons share: finding the API, form keys, the player's items and
// perks, what the character has learned (kept in the save), and the "who may use it, and when it
// applies itself" part of a config entry with its settings-page rows. Uses only the public API
// (VoiceCastingAPI.h) and the game; copy what helps for an add-on of your own.

#include "VoiceCastingAPI.h"

#include <functional>
#include <set>

namespace vcsub
{
	using namespace VoiceCastingAPI;
	using json = nlohmann::ordered_json;

	inline IVoiceCasting* api = nullptr;

	// VoiceCasting.dll's interface through its exported function, once every plugin has loaded
	// (kPostPostLoad): it doesn't depend on which plugin SKSE loaded first
	inline bool find_api()
	{
		auto* module = GetModuleHandleW(L"VoiceCasting");
		auto  get = module ? reinterpret_cast<GetAPI_t>(GetProcAddress(module, "VoiceCasting_GetAPI")) : nullptr;
		api = get ? get(kVersion) : nullptr;
		if (!api || !VC_API_HAS(api, Show)) {
			logs::error("VoiceCasting.dll 0.9.6 or later is not loaded; this add-on does nothing without it");
			api = nullptr;
		}
		return api != nullptr;
	}

	// "Skyrim.esm|0x012FCD": the plugin and the form's id within it ("" for a form made in game)
	inline std::string form_key(const RE::TESForm* a_form)
	{
		const auto* file = a_form ? a_form->GetFile(0) : nullptr;
		if (!file) {
			return {};
		}
		const auto local = a_form->GetFormID() & (file->IsLight() ? 0xFFF : 0xFFFFFF);
		return std::format("{}|0x{:06X}", file->GetFilename(), local);
	}

	inline RE::TESForm* form_of(const std::string& a_key)
	{
		const auto bar = a_key.find("|0x");
		auto*      data = RE::TESDataHandler::GetSingleton();
		if (bar == std::string::npos || !data) {
			return nullptr;
		}
		const auto local = static_cast<RE::FormID>(std::strtoul(a_key.c_str() + bar + 3, nullptr, 16));
		return RE::TESForm::LookupByID(data->LookupFormID(local, a_key.substr(0, bar)));
	}

	// a form's name for a menu ("|" would split a menu's entries)
	inline std::string name_of(const RE::TESForm* a_form, const std::string& a_fallback = "(unknown)")
	{
		std::string name = a_form && a_form->GetName() ? a_form->GetName() : "";
		if (name.empty()) {
			name = a_fallback;
		}
		std::ranges::replace(name, '|', '/');
		return name;
	}

	inline std::string name_of_key(const std::string& a_key)
	{
		return name_of(form_of(a_key), a_key);
	}

	inline std::string num(double a_value)
	{
		return std::format("{:g}", a_value);
	}

	// ---- contexts ----
	inline std::string text(Context* a_context, const char* a_name)
	{
		std::string out(api->GetString(a_context, a_name, nullptr, 0), '\0');
		api->GetString(a_context, a_name, out.data(), out.size() + 1);
		return out;
	}

	inline void scale(Context* a_context, const char* a_name, float a_factor)
	{
		float value = 1.0f;
		if (a_factor != 1.0f && api->GetFloat(a_context, a_name, &value)) {
			api->SetFloat(a_context, a_name, value * a_factor);
		}
	}

	// one row of a settings page (IVoiceCasting::MenuOption)
	inline void option(Context* a_page, const char* a_type, const std::string& a_id, const std::string& a_label, const std::string& a_value = {}, const std::string& a_extra = {},
		const std::string& a_help = {})
	{
		api->MenuOption(a_page, a_type, a_id.c_str(), a_label.c_str(), a_value.c_str(), a_extra.c_str(), a_help.c_str());
	}

	inline void slider(Context* a_page, const std::string& a_id, const std::string& a_label, double a_value, const char* a_range, const std::string& a_help = {})
	{
		option(a_page, "slider", a_id, a_label, num(a_value), a_range, a_help);
	}

	// ---- the player's items and perks ----
	struct Item
	{
		RE::TESBoundObject* object;
		bool                worn;
	};

	inline std::vector<Item> inventory()
	{
		std::vector<Item> out;
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			for (const auto& [object, entry] : player->GetInventory()) {
				if (object && entry.first > 0 && object->GetName() && *object->GetName()) {
					out.push_back({ object, entry.second && entry.second->IsWorn() });
				}
			}
		}
		std::ranges::sort(out, [](const Item& a, const Item& b) { return _stricmp(a.object->GetName(), b.object->GetName()) < 0; });
		return out;
	}

	// the player carries (or wears) one of these
	inline bool has_item(const std::vector<std::string>& a_keys, bool a_worn)
	{
		if (a_keys.empty()) {
			return false;
		}
		std::set<RE::FormID> wanted;
		for (const auto& key : a_keys) {
			if (const auto* form = form_of(key)) {
				wanted.insert(form->GetFormID());
			}
		}
		if (wanted.empty()) {
			return false;
		}
		return std::ranges::any_of(inventory(), [&](const Item& i) { return wanted.contains(i.object->GetFormID()) && (!a_worn || i.worn); });
	}

	inline bool has_perk(const std::string& a_key)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* perk = form_of(a_key);
		return player && perk && perk->Is(RE::FormType::Perk) && player->HasPerk(perk->As<RE::BGSPerk>());
	}

	inline std::vector<RE::BGSPerk*> perks_owned()
	{
		std::vector<RE::BGSPerk*> out;
		auto*                     player = RE::PlayerCharacter::GetSingleton();
		auto*                     data = RE::TESDataHandler::GetSingleton();
		if (player && data) {
			for (auto* perk : data->GetFormArray<RE::BGSPerk>()) {
				if (perk && perk->GetName() && *perk->GetName() && player->HasPerk(perk)) {
					out.push_back(perk);
				}
			}
		}
		std::ranges::sort(out, [](const RE::BGSPerk* a, const RE::BGSPerk* b) { return _stricmp(a->GetName(), b->GetName()) < 0; });
		return out;
	}

	// ---- what this character has learned: ids, kept in the save's SKSE co-save ----
	inline std::set<std::string> learned;

	// ---- this character's own settings: what the player changed in the MCM, kept in the save ----
	// The add-on's shipped JSON is never written: it is the starting point for every character. A
	// change made in game is kept with the save that made it (one per character, and per save), and
	// "reset" goes back to the shipped file. editsToSave returns the settings as JSON text ("" when
	// nothing was changed); editsLoaded gets that text back after a load ("" for a save without
	// any, or a new game: use the shipped settings).
	inline std::function<std::string()>                   editsToSave;
	inline std::function<void(const std::string&)> editsLoaded;

	namespace detail
	{
		inline constexpr std::uint32_t kRecord = 'LRND';
		inline constexpr std::uint32_t kEdits = 'EDIT';

		inline void save_edits(SKSE::SerializationInterface* a_intfc)
		{
			const auto text = editsToSave ? editsToSave() : std::string{};
			if (text.empty() || !a_intfc->OpenRecord(kEdits, 1)) {
				return;
			}
			const auto length = static_cast<std::uint32_t>(text.size());
			a_intfc->WriteRecordData(&length, sizeof(length));
			a_intfc->WriteRecordData(text.data(), length);
		}

		inline void save(SKSE::SerializationInterface* a_intfc)
		{
			save_edits(a_intfc);
			if (!a_intfc->OpenRecord(kRecord, 1)) {
				return;
			}
			const auto count = static_cast<std::uint32_t>(learned.size());
			a_intfc->WriteRecordData(&count, sizeof(count));
			for (const auto& id : learned) {
				const auto length = static_cast<std::uint32_t>(id.size());
				a_intfc->WriteRecordData(&length, sizeof(length));
				a_intfc->WriteRecordData(id.data(), length);
			}
		}

		inline std::function<void()> afterLoad;

		inline void load(SKSE::SerializationInterface* a_intfc)
		{
			learned.clear();
			std::string   edits;
			std::uint32_t type = 0, version = 0, length = 0;
			while (a_intfc->GetNextRecordInfo(type, version, length)) {
				if (type == kEdits) {
					std::uint32_t size = 0;
					a_intfc->ReadRecordData(&size, sizeof(size));
					edits.assign(size < (16u << 20) ? size : 0, '\0');
					a_intfc->ReadRecordData(edits.data(), static_cast<std::uint32_t>(edits.size()));
					continue;
				}
				if (type != kRecord) {
					continue;
				}
				std::uint32_t count = 0;
				a_intfc->ReadRecordData(&count, sizeof(count));
				for (std::uint32_t i = 0; i < count && i < 10000; ++i) {
					std::uint32_t size = 0;
					a_intfc->ReadRecordData(&size, sizeof(size));
					std::string id(size < 4096 ? size : 0, '\0');
					a_intfc->ReadRecordData(id.data(), static_cast<std::uint32_t>(id.size()));
					learned.insert(std::move(id));
				}
			}
			if (editsLoaded) {
				editsLoaded(edits);
			}
			if (afterLoad) {
				afterLoad();
			}
		}

		inline void revert(SKSE::SerializationInterface*)
		{
			learned.clear();
			if (editsLoaded) {
				editsLoaded({});  // a new game, or before a load: the shipped settings
			}
		}
	}

	// a_uniqueId: four letters of your own; a_afterLoad: called once a save's learned ids are read
	inline void keep_learned(std::uint32_t a_uniqueId, std::function<void()> a_afterLoad = {})
	{
		detail::afterLoad = std::move(a_afterLoad);
		auto* serialization = SKSE::GetSerializationInterface();
		serialization->SetUniqueID(a_uniqueId);
		serialization->SetSaveCallback(detail::save);
		serialization->SetLoadCallback(detail::load);
		serialization->SetRevertCallback(detail::revert);
	}

	// ---- items the player gains: for things an item teaches ----
	inline std::function<void(RE::TESBoundObject*)> onGain;

	class GainSink : public RE::BSTEventSink<RE::TESContainerChangedEvent>
	{
	public:
		RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
		{
			if (a_event && a_event->newContainer == 0x14 && onGain) {  // into the player's inventory
				if (auto* object = RE::TESForm::LookupByID<RE::TESBoundObject>(a_event->baseObj)) {
					SKSE::GetTaskInterface()->AddTask([object] { onGain(object); });
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	// a_onGain is called (main thread) for each item the player picks up, buys or is given
	inline void watch_gains(std::function<void(RE::TESBoundObject*)> a_onGain)
	{
		static GainSink sink;
		onGain = std::move(a_onGain);
		if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
			events->AddEventSink<RE::TESContainerChangedEvent>(&sink);
		}
	}

	// everything carried right now, as if just gained (after a load, or a change of who teaches what)
	inline void scan_inventory()
	{
		if (onGain) {
			for (const auto& item : inventory()) {
				onGain(item.object);
			}
		}
	}

	// Every other add-on's own entries, dropped in as files: each .json in a_folder holding
	// { "<a_list>": [ ... ] }. Other mods add words and recitations this way, without editing the
	// add-on's own file. Comments are allowed.
	inline std::vector<nlohmann::json> dropped_in(const std::string& a_folder, const char* a_list)
	{
		std::vector<nlohmann::json> out;
		std::error_code             ec;
		std::vector<std::filesystem::path> files;
		for (const auto& item : std::filesystem::directory_iterator(a_folder, ec)) {
			if (item.path().extension() == ".json") {
				files.push_back(item.path());
			}
		}
		std::ranges::sort(files);  // the same order every time
		for (const auto& path : files) {
			try {
				std::ifstream in(path);
				const auto    doc = nlohmann::json::parse(in, nullptr, true, true);
				for (const auto& item : doc.value(a_list, nlohmann::json::array())) {
					out.push_back(item);
				}
				logs::info("{}: added from {}", a_list, path.filename().string());
			} catch (const std::exception& e) {
				logs::error("{} is not valid JSON: {}", path.string(), e.what());
			}
		}
		return out;
	}

	// ---- who may use an entry, and when it applies itself ----
	// Three ways to get an entry, any mix of them:
	//   learned for good: the first time an item is gained (learnFrom) or a perk is held
	//     (learnFromPerk), the character knows it from then on
	//   usable while held: only while an item is carried (usableWhileCarried) or worn
	//     (usableWhileWorn), or a perk is held (usableWithPerk)
	//   automatic: applies to every voice cast by itself while an item is worn or carried or a perk
	//     held (autoWhenWorn, autoWhenCarried, autoWithPerk)
	// With none of the first two set, everyone can use it. needsPerk is a further requirement on
	// top of all of them.
	struct Access
	{
		std::vector<std::string> learnFrom;      // items that teach it for good
		std::vector<std::string> learnFromPerk;  // perks that teach it for good
		std::vector<std::string> useCarried;     // usable while one of these is carried
		std::vector<std::string> useWorn;        // ... or worn
		std::vector<std::string> usePerk;        // ... or while one of these perks is held
		std::string              needsPerk;      // usable only with this perk
		std::vector<std::string> autoWorn;       // applies to every voice cast while one of these is worn
		std::vector<std::string> autoCarried;    // ... or carried
		std::vector<std::string> autoPerk;       // ... or while the player has one of these perks

		void read(const nlohmann::json& a_item)
		{
			const auto list = [&](const char* a_name) {
				std::vector<std::string> out;
				if (const auto it = a_item.find(a_name); it != a_item.end() && it->is_array()) {
					for (const auto& v : *it) {
						if (v.is_string()) {
							out.push_back(v.get<std::string>());
						}
					}
				}
				return out;
			};
			learnFrom = list("learnFrom");
			learnFromPerk = list("learnFromPerk");
			useCarried = list("usableWhileCarried");
			useWorn = list("usableWhileWorn");
			usePerk = list("usableWithPerk");
			needsPerk = a_item.value("needsPerk", "");
			autoWorn = list("autoWhenWorn");
			autoCarried = list("autoWhenCarried");
			autoPerk = list("autoWithPerk");
		}

		void write(json& a_item) const
		{
			a_item["learnFrom"] = learnFrom;
			a_item["learnFromPerk"] = learnFromPerk;
			a_item["usableWhileCarried"] = useCarried;
			a_item["usableWhileWorn"] = useWorn;
			a_item["usableWithPerk"] = usePerk;
			a_item["needsPerk"] = needsPerk;
			a_item["autoWhenWorn"] = autoWorn;
			a_item["autoWhenCarried"] = autoCarried;
			a_item["autoWithPerk"] = autoPerk;
		}

		bool teaches(const RE::TESBoundObject* a_object) const
		{
			const auto key = form_key(a_object);
			return !key.empty() && std::ranges::any_of(learnFrom, [&](const std::string& k) { return _stricmp(k.c_str(), key.c_str()) == 0; });
		}

		bool gated() const { return !learnFrom.empty() || !learnFromPerk.empty() || !useCarried.empty() || !useWorn.empty() || !usePerk.empty(); }

		// a perk that teaches it is held now: learned for good (true when it was just learned)
		bool learn_from_perks(const std::string& a_id) const
		{
			if (learned.contains(a_id) || std::ranges::none_of(learnFromPerk, [](const std::string& k) { return has_perk(k); })) {
				return false;
			}
			learned.insert(a_id);
			return true;
		}

		// usable now because of something held (not learned)
		bool held() const
		{
			return has_item(useCarried, false) || has_item(useWorn, true) || std::ranges::any_of(usePerk, [](const std::string& k) { return has_perk(k); });
		}

		// the character may use it: known (learned for good, or something held lets them) when
		// anything gates it, and with the perk when it needs one
		bool available(const std::string& a_id) const
		{
			learn_from_perks(a_id);
			return (!gated() || learned.contains(a_id) || held()) && (needsPerk.empty() || has_perk(needsPerk));
		}

		// it applies to this cast by itself
		bool automatic() const
		{
			return has_item(autoWorn, true) || has_item(autoCarried, false) || std::ranges::any_of(autoPerk, [](const std::string& k) { return has_perk(k); });
		}

		bool any_automatic() const { return !autoWorn.empty() || !autoCarried.empty() || !autoPerk.empty(); }

		// a short word for the settings page: how this character has it now
		std::string state(const std::string& a_id) const
		{
			if (!needsPerk.empty() && !has_perk(needsPerk)) {
				return "needs a perk";
			}
			if (any_automatic() && automatic()) {
				return "automatic";
			}
			if (!gated()) {
				return "";
			}
			learn_from_perks(a_id);
			return learned.contains(a_id) ? "learned" : held() ? "while held" : "not known";
		}
	};

	// the menu entries last offered, so a chosen index can be turned back into a form
	inline std::vector<std::string> menuCarried, menuWorn, menuPerks;

	// the "Learning and automatic use" rows for one entry
	inline void access_rows(Context* a_page, const Access& a_access, const std::string& a_id, const std::string& a_what)
	{
		const auto choices = [](std::vector<std::string>& a_keys, const std::vector<std::pair<std::string, std::string>>& a_named) {
			std::string extra = "(cancel)";
			a_keys.clear();
			for (const auto& [key, name] : a_named) {
				if (a_keys.size() >= 110) {
					break;
				}
				a_keys.push_back(key);
				extra += "|" + name;
			}
			return extra;
		};
		std::vector<std::pair<std::string, std::string>> carried, worn, perks;
		for (const auto& item : inventory()) {
			if (const auto key = form_key(item.object); !key.empty()) {
				carried.emplace_back(key, name_of(item.object));
				if (item.worn) {
					worn.emplace_back(key, name_of(item.object));
				}
			}
		}
		for (const auto* perk : perks_owned()) {
			if (const auto key = form_key(perk); !key.empty()) {
				perks.emplace_back(key, name_of(perk));
			}
		}
		const auto carriedExtra = choices(menuCarried, carried);
		const auto wornExtra = choices(menuWorn, worn);
		const auto perkExtra = choices(menuPerks, perks);
		// what is set shows under its menu, each a button that removes it
		const auto listed = [&](const std::vector<std::string>& a_keys, const char* a_prefix) {
			for (std::size_t i = 0; i < a_keys.size(); ++i) {
				option(a_page, "button", std::format("{}{}", a_prefix, i), "      " + name_of_key(a_keys[i]), "Remove", "", "Select to take it off this list.");
			}
		};

		const auto now = a_access.state(a_id);
		option(a_page, "header", "", "Who can use it");
		option(a_page, "info", "", "Right now", now.empty() ? "everyone" : now == "while held" ? "yes, while you hold it" : now == "learned" ? "learned" : now,
			"With nothing set below, every character can use it. Each item or perk you add here limits it to characters who have it.");
		if (a_access.gated()) {
			option(a_page, "button", "acc.known", "This character has learned it", learned.contains(a_id) ? "Yes" : "No", "",
				"Select to teach it to this character, or to make them forget it, by hand.");
		}
		option(a_page, "menu", "acc.teach", "Learned for good on first getting...", "(add an item)", carriedExtra,
			"The first time a character gets this item, they learn this " + a_what + " for good. The list is what you carry now.");
		listed(a_access.learnFrom, "acc.unteach.");
		option(a_page, "menu", "acc.teachperk", "Learned for good on taking the perk...", "(add a perk)", perkExtra,
			"A character who takes this perk learns this " + a_what + " for good, even if the perk is later removed.");
		listed(a_access.learnFromPerk, "acc.unteachperk.");
		option(a_page, "menu", "acc.usecarry", "Usable only while carrying...", "(add an item)", carriedExtra,
			"Usable while this item is in the inventory, unless learned for good.");
		listed(a_access.useCarried, "acc.unusecarry.");
		option(a_page, "menu", "acc.useworn", "Usable only while wearing...", "(add an item)", wornExtra,
			"Usable while this is worn, unless learned for good. The list is what you are wearing now.");
		listed(a_access.useWorn, "acc.unuseworn.");
		option(a_page, "menu", "acc.useperk", "Usable only with the perk...", "(add a perk)", perkExtra,
			"Usable while the character has this perk, unless learned for good.");
		listed(a_access.usePerk, "acc.unuseperk.");
		const auto bar = perkExtra.find('|');
		option(a_page, "menu", "acc.perk", "Always needs the perk", a_access.needsPerk.empty() ? "(none)" : name_of_key(a_access.needsPerk), "(none)" + (bar == std::string::npos ? std::string{} : perkExtra.substr(bar)),
			"On top of everything above: without this perk it can't be used at all. The list is the perks you have now.");
		option(a_page, "header", "", "Applies by itself (without saying it)");
		option(a_page, "menu", "acc.worn", "To every cast while wearing...", "(add an item)", wornExtra,
			"While this is worn, this " + a_what + " applies to every voice cast by itself.");
		listed(a_access.autoWorn, "acc.unworn.");
		option(a_page, "menu", "acc.carry", "To every cast while carrying...", "(add an item)", carriedExtra,
			"While this is in the inventory, this " + a_what + " applies to every voice cast by itself.");
		listed(a_access.autoCarried, "acc.uncarry.");
		option(a_page, "menu", "acc.autoperk", "To every cast with the perk...", "(add a perk)", perkExtra,
			"While the character has this perk, this " + a_what + " applies to every voice cast by itself.");
		listed(a_access.autoPerk, "acc.unautoperk.");
	}

	// a change to one of those rows; false when a_option is not one of them
	inline bool access_change(Access& a_access, const std::string& a_id, const std::string& a_option, const std::string& a_value)
	{
		if (!a_option.starts_with("acc.")) {
			return false;
		}
		const auto index = static_cast<std::size_t>(std::atoi(a_value.c_str()));
		const auto add = [&](std::vector<std::string>& a_to, const std::vector<std::string>& a_from) {
			if (index >= 1 && index <= a_from.size() && std::ranges::find(a_to, a_from[index - 1]) == a_to.end()) {
				a_to.push_back(a_from[index - 1]);
			}
		};
		const auto remove = [&](std::vector<std::string>& a_from, const char* a_prefix) {
			const auto n = static_cast<std::size_t>(std::atoi(a_option.c_str() + std::strlen(a_prefix)));
			if (n < a_from.size()) {
				a_from.erase(a_from.begin() + n);
			}
		};
		if (a_option == "acc.known") {
			if (!learned.erase(a_id)) {
				learned.insert(a_id);
			}
		} else if (a_option == "acc.teach") {
			add(a_access.learnFrom, menuCarried);
		} else if (a_option == "acc.teachperk") {
			add(a_access.learnFromPerk, menuPerks);
		} else if (a_option == "acc.usecarry") {
			add(a_access.useCarried, menuCarried);
		} else if (a_option == "acc.useworn") {
			add(a_access.useWorn, menuWorn);
		} else if (a_option == "acc.useperk") {
			add(a_access.usePerk, menuPerks);
		} else if (a_option.starts_with("acc.unteachperk.")) {
			remove(a_access.learnFromPerk, "acc.unteachperk.");
		} else if (a_option.starts_with("acc.unusecarry.")) {
			remove(a_access.useCarried, "acc.unusecarry.");
		} else if (a_option.starts_with("acc.unuseworn.")) {
			remove(a_access.useWorn, "acc.unuseworn.");
		} else if (a_option.starts_with("acc.unuseperk.")) {
			remove(a_access.usePerk, "acc.unuseperk.");
		} else if (a_option == "acc.perk") {
			a_access.needsPerk = index >= 1 && index <= menuPerks.size() ? menuPerks[index - 1] : std::string{};
		} else if (a_option == "acc.worn") {
			add(a_access.autoWorn, menuWorn);
		} else if (a_option == "acc.carry") {
			add(a_access.autoCarried, menuCarried);
		} else if (a_option == "acc.autoperk") {
			add(a_access.autoPerk, menuPerks);
		} else if (a_option.starts_with("acc.unteach.")) {
			remove(a_access.learnFrom, "acc.unteach.");
		} else if (a_option.starts_with("acc.unworn.")) {
			remove(a_access.autoWorn, "acc.unworn.");
		} else if (a_option.starts_with("acc.uncarry.")) {
			remove(a_access.autoCarried, "acc.uncarry.");
		} else if (a_option.starts_with("acc.unautoperk.")) {
			remove(a_access.autoPerk, "acc.unautoperk.");
		}
		return true;
	}

	inline void write_json(const std::string& a_path, const json& a_doc)
	{
		std::ofstream out(a_path, std::ios::trunc);
		out << a_doc.dump(4) << "\n";
	}
}
