#include "table.h"

namespace table
{
	namespace
	{
		std::shared_mutex                            g_lock;
		std::unordered_map<std::string, std::string> g_codes;  // "plugin.esp|0x00080b" -> "Ka Dobi"
		std::unordered_map<std::string, std::string> g_keys;   // "kadobi" -> "plugin.esp|0x00080b"

		// "Ka Dobi", "ka do bi" -> "kadobi"
		std::string letters(const std::string& a_text)
		{
			std::string out;
			for (const unsigned char c : a_text) {
				if (std::isalpha(c)) {
					out += static_cast<char>(std::tolower(c));
				}
			}
			return out;
		}

		std::string lower(std::string a_text)
		{
			for (auto& c : a_text) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_text;
		}

		// "kAdObI zIfe" -> "Kadobi Zife"
		std::string title_case(const std::string& a_code)
		{
			std::string out = lower(a_code);
			bool        start = true;
			for (auto& c : out) {
				if (c == ' ') {
					start = true;
				} else if (start) {
					c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
					start = false;
				}
			}
			return out;
		}

		// the same key VC_Incant.SpellKey builds: defining plugin + local form id
		std::string key_of(const RE::SpellItem* a_spell)
		{
			const auto* file = a_spell->GetFile(0);
			if (!file) {
				return {};
			}
			const auto id = a_spell->GetFormID();
			const auto local = file->IsLight() ? (id & 0xFFF) : (id & 0xFFFFFF);
			return lower(std::format("{}|0x{:06x}", file->GetFilename(), local));
		}
	}

	bool load(const std::string& a_path)
	{
		std::ifstream in(a_path);
		if (!in) {
			logs::warn("table: cannot open {}", a_path);
			return false;
		}
		nlohmann::json doc;
		try {
			in >> doc;
		} catch (const std::exception& e) {
			logs::warn("table: {} is not valid JSON ({})", a_path, e.what());
			return false;
		}

		std::unordered_map<std::string, std::string> codes;
		if (const auto strings = doc.find("string"); strings != doc.end() && strings->is_object()) {
			for (const auto& [key, value] : strings->items()) {
				if (key.starts_with("k|") && value.is_string()) {
					codes.emplace(lower(key.substr(2)), title_case(value.get<std::string>()));
				}
			}
		}
		std::unordered_map<std::string, std::string> keys;
		for (const auto& [key, code] : codes) {
			keys.emplace(letters(code), key);
		}
		{
			std::unique_lock lock(g_lock);
			g_codes = std::move(codes);
			g_keys = std::move(keys);
		}
		logs::info("table: {} incantations from {}", size(), a_path);
		return true;
	}

	std::string display(const RE::SpellItem* a_spell)
	{
		if (!a_spell) {
			return {};
		}
		const auto       key = key_of(a_spell);
		std::shared_lock lock(g_lock);
		const auto       it = g_codes.find(key);
		return it == g_codes.end() ? std::string{} : it->second;
	}

	void set(const std::unordered_map<std::string, std::string>& a_codes)
	{
		std::unordered_map<std::string, std::string> codes;
		std::unordered_map<std::string, std::string> keys;
		for (const auto& [key, code] : a_codes) {
			codes.emplace(lower(key), title_case(code));
			keys.emplace(letters(code), lower(key));
		}
		std::unique_lock lock(g_lock);
		g_codes = std::move(codes);
		g_keys = std::move(keys);
	}

	std::string key_for(const std::string& a_spoken)
	{
		std::shared_lock lock(g_lock);
		const auto       it = g_keys.find(letters(a_spoken));
		return it == g_keys.end() ? std::string{} : it->second;
	}

	std::size_t size()
	{
		std::shared_lock lock(g_lock);
		return g_codes.size();
	}

	std::string key_of_spell(const RE::SpellItem* a_spell)
	{
		return a_spell ? key_of(a_spell) : std::string{};
	}

	namespace
	{
		std::atomic<int> g_spelling = 0;

		bool is_vowel(char a_c)
		{
			return a_c == 'a' || a_c == 'e' || a_c == 'i' || a_c == 'o' || a_c == 'u';
		}

		// Broad (phonemic) IPA, which writes every incantation sound with a plain letter: /a/ for the a
		// of father, /r/ for the English r, as dictionaries do. The narrow symbols (U+0251, U+0279) are not in
		// Skyrim's default UI font, which shows them as blanks, so they are never written.
		std::string ipa_letter(char a_c)
		{
			return std::string(1, a_c);
		}

		// "dibi" -> "di.bi": a dot between syllables, when the word is consonant-vowel pairs (every
		// generated incantation is); anything else is written letter for letter
		std::string ipa_word(const std::string& a_word)
		{
			bool pairs = a_word.size() % 2 == 0;
			for (std::size_t i = 0; pairs && i < a_word.size(); ++i) {
				pairs = std::isalpha(static_cast<unsigned char>(a_word[i])) && is_vowel(a_word[i]) == (i % 2 == 1);
			}
			std::string out;
			for (std::size_t i = 0; i < a_word.size(); ++i) {
				if (pairs && i > 0 && i % 2 == 0) {
					out += '.';
				}
				out += ipa_letter(a_word[i]);
			}
			return out;
		}
	}

	void set_spelling(int a_spelling)
	{
		g_spelling = a_spelling;
	}

	std::string shown(const std::string& a_code)
	{
		if (g_spelling != 1 || a_code.empty()) {
			return a_code;
		}
		std::string out = "/";
		std::string word;
		bool        first = true;
		const auto  flush = [&] {
            if (!word.empty()) {
                if (!first) {
                    out += ' ';
                }
                out += ipa_word(word);
                first = false;
                word.clear();
            }
		};
		for (const char c : lower(a_code)) {
			if (c == ' ') {
				flush();
			} else {
				word += c;
			}
		}
		flush();
		return out + "/";
	}
}
