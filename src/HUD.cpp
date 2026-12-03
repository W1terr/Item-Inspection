#include "HUD.h"

#include "Lang.h"

namespace HUD
{
	namespace
	{
		constexpr auto  kHoldMode = "MovementDisabled";
		constexpr auto  kHintName = "ItemInspectionHint";
		constexpr auto  kHintPath = "_root.ItemInspectionHint";
		constexpr float kHintWidth = 1100.0f;
		constexpr float kHintMargin = 40.0f;  // from the screen's edges

		RE::GPtr<RE::GFxMovieView> HUDMovie()
		{
			const auto ui = RE::UI::GetSingleton();
			const auto menu = ui ? ui->GetMenu(RE::HUDMenu::MENU_NAME) : nullptr;
			return menu ? menu->uiMovie : nullptr;
		}

		template <class F>
		void OnUIThread(F&& a_func)
		{
			SKSE::GetTaskInterface()->AddUITask([func = std::forward<F>(a_func)]() {
				if (const auto movie = HUDMovie()) {
					func(*movie);
				}
			});
		}

		void AddShadow(RE::GFxMovieView& a_movie, RE::GFxValue& a_object)
		{
			// distance, angle, color, alpha, blurX, blurY, strength
			std::array<RE::GFxValue, 7> shadowArgs;
			for (std::size_t i = 0; const double v : { 1.5, 45.0, 0.0, 0.9, 3.0, 3.0, 1.5 }) {
				shadowArgs[i++].SetNumber(v);
			}
			RE::GFxValue shadow;
			a_movie.CreateObject(&shadow, "flash.filters.DropShadowFilter", shadowArgs.data(), static_cast<std::uint32_t>(shadowArgs.size()));
			if (shadow.IsObject()) {
				RE::GFxValue filters;
				a_movie.CreateArray(&filters);
				filters.PushBack(shadow);
				a_object.SetMember("filters", filters);
			}
		}

		// ---- the crosshair item info ----

		// The HUD's own rollover ("Take <name>", weight, value) is one of the elements our hold mode hides (vanilla HUD,
		// moreHUD's widgets follow the mode too). Nothing of the HUD's script is replaced: 3.0 put a filter in front of
		// SetCrosshairTarget, which froze the rollover for good in some load orders (moreHUD + BTPS).
		constexpr double kMaxRemovableDepth = 1048575.0;  // AS2 can't remove objects above this depth

		std::atomic<bool> holdMode{ false };          // game thread: our HUD mode should be on (read by the UI tasks)
		std::atomic<bool> rolloverWanted{ false };    // game thread: an item is held
		std::atomic<bool> refreshCrosshair{ false };  // game thread: publish the crosshair target again next frame

		// Better Third Person Selection draws its own crosshair widget (a copy of the HUD's rollover text, the HUD's own
		// one hidden); while an item is held it's hidden through BTPS's API (V0, its BTPS_API_decl.h)
		namespace BTPS
		{
			class API_V0
			{
			public:
				virtual bool GetSelectionEnabled() noexcept = 0;
				virtual bool GetWidget3DEnabled() noexcept = 0;
				virtual void HideSelectionWidget(std::string a_source) noexcept = 0;
				virtual void ShowSelectionWidget(std::string a_source) noexcept = 0;
			};

			constexpr auto kSource = "ItemInspection";  // short: no heap string handed to the other DLL

			API_V0* Get()
			{
				static API_V0* api{ nullptr };
				static bool    requested{ false };
				if (!requested) {
					requested = true;
					if (const auto module = GetModuleHandleW(L"BetterThirdPersonSelection.dll")) {
						using Request = void* (*)(int);
						if (const auto request = reinterpret_cast<Request>(GetProcAddress(module, "RequestPluginAPI"))) {
							api = static_cast<API_V0*>(request(0));
						}
						logs::info("Better Third Person Selection {}", api ? "found: its widget is hidden while an item is held" : "found without its API");
					}
				}
				return api;
			}
		}

		// a free depth on a_parent that AS2 can still remove (getNextHighestDepth can be above that when another mod put
		// something very high; then removeMovieClip / removeTextField do nothing and our text would stay for good)
		double RemovableDepth(RE::GFxValue& a_parent, double a_fallback)
		{
			RE::GFxValue next;
			a_parent.Invoke("getNextHighestDepth", &next);
			const double depth = next.IsNumber() ? next.GetNumber() : a_fallback;
			if (depth >= 0.0 && depth <= kMaxRemovableDepth) {
				return depth;
			}
			for (double candidate = kMaxRemovableDepth; candidate > kMaxRemovableDepth - 2000.0; candidate -= 1.0) {
				RE::GFxValue at;
				RE::GFxValue arg;
				arg.SetNumber(candidate);
				a_parent.Invoke("getInstanceAtDepth", &at, &arg, 1);
				if (at.IsUndefined() || at.IsNull()) {
					return candidate;
				}
			}
			return a_fallback;
		}

		void SetVisible(RE::GFxValue& a_object, bool a_visible)
		{
			RE::GFxValue value;
			value.SetBoolean(a_visible);
			a_object.SetMember("_visible", value);
		}

		// a text field on the HUD's root (placed by Layout), in the game's font with a shadow
		RE::GFxValue MakeHint(RE::GFxMovieView& a_movie)
		{
			RE::GFxValue field;
			a_movie.GetVariable(&field, kHintPath);
			if (field.IsDisplayObject()) {
				return field;
			}
			RE::GFxValue root;
			if (!a_movie.GetVariable(&root, "_root") || !root.IsObject()) {
				return {};
			}
			std::array<RE::GFxValue, 6> args;
			args[0].SetString(kHintName);
			args[1].SetNumber(RemovableDepth(root, 9000.0));
			args[2].SetNumber(0.0);
			args[3].SetNumber(0.0);
			args[4].SetNumber(kHintWidth);
			args[5].SetNumber(40.0);
			root.Invoke("createTextField", &field, args);
			if (!field.IsDisplayObject()) {
				a_movie.GetVariable(&field, kHintPath);  // some players don't return the new field
			}
			if (!field.IsDisplayObject()) {
				logs::warn("Couldn't add the hint to the HUD");
				return {};
			}
			RE::GFxValue value;
			value.SetBoolean(true);
			field.SetMember("embedFonts", value);
			value.SetBoolean(false);
			field.SetMember("selectable", value);

			AddShadow(a_movie, field);
			return field;
		}

		// where the hint is and how big, from the settings (each time it's shown: they can change in between)
		void Layout(RE::GFxMovieView& a_movie, RE::GFxValue& a_field, float a_x, float a_y, float a_size)
		{
			const auto   rect = a_movie.GetVisibleFrameRect();
			const double x = std::clamp(a_x, 0.0f, 100.0f) / 100.0;
			const double y = std::clamp(a_y, 0.0f, 100.0f) / 100.0;
			const double height = a_size * 2.0 + 4.0;
			const double left = rect.left + kHintMargin;
			const double top = rect.top + kHintMargin * 0.5;
			RE::GFxValue value;
			value.SetNumber(left + (rect.right - rect.left - 2.0 * kHintMargin - kHintWidth) * x);
			a_field.SetMember("_x", value);
			value.SetNumber(top + (rect.bottom - rect.top - kHintMargin - height) * y);
			a_field.SetMember("_y", value);
			value.SetNumber(height);
			a_field.SetMember("_height", value);

			RE::GFxValue format;
			a_movie.CreateObject(&format, "TextFormat");
			if (format.IsObject()) {
				value.SetString("$EverywhereMediumFont");
				format.SetMember("font", value);
				value.SetNumber(a_size);
				format.SetMember("size", value);
				value.SetNumber(0xFFFFFF);
				format.SetMember("color", value);
				value.SetString(x < 0.34 ? "left" : x > 0.66 ? "right" : "center");  // lines up with the side it's near
				format.SetMember("align", value);
				a_field.Invoke("setNewTextFormat", nullptr, &format, 1);
			}
		}

		// ---- the item info panel ----

		constexpr auto  kInfoName = "ItemInspectionInfo";
		constexpr auto  kInfoPath = "_root.ItemInspectionInfo";
		constexpr float kInfoWidth = 440.0f;
		constexpr float kInfoMargin = 70.0f;  // from the screen's side
		// item card types (the inventory's InventoryDefines.ICT_*)
		constexpr int kCardArmor = 1;
		constexpr int kCardWeapon = 2;

		void RemoveInfo(RE::GFxMovieView& a_movie)
		{
			RE::GFxValue clip;
			if (a_movie.GetVariable(&clip, kInfoPath) && clip.IsDisplayObject()) {
				SetVisible(clip, false);  // gone even if it can't be removed
				clip.Invoke("removeMovieClip");
			}
		}

		// the panel's clip, emptied (the one from before if it's still there)
		RE::GFxValue InfoClip(RE::GFxMovieView& a_movie, RE::GFxValue& a_root)
		{
			RE::GFxValue clip;
			if (a_movie.GetVariable(&clip, kInfoPath) && clip.IsDisplayObject()) {
				for (const auto name : { "NameText", "StatsText", "NotesText", "EffectsText" }) {
					RE::GFxValue field;
					if (clip.GetMember(name, &field) && field.IsDisplayObject()) {
						field.Invoke("removeTextField");
					}
				}
				clip.Invoke("clear");  // the line
				SetVisible(clip, true);
				return clip;
			}
			std::array<RE::GFxValue, 2> clipArgs;
			clipArgs[0].SetString(kInfoName);
			clipArgs[1].SetNumber(RemovableDepth(a_root, 9001.0));
			a_root.Invoke("createEmptyMovieClip", &clip, clipArgs);
			if (!clip.IsDisplayObject()) {
				a_movie.GetVariable(&clip, kInfoPath);
			}
			return clip;
		}

		std::string Escaped(std::string_view a_text)
		{
			std::string out;
			for (const char c : a_text) {
				switch (c) {
				case '&':
					out += "&amp;";
					break;
				case '<':
					out += "&lt;";
					break;
				case '>':
					out += "&gt;";
					break;
				default:
					out += c;
				}
			}
			return out;
		}

		std::optional<double> Number(const RE::GFxValue& a_card, const char* a_name)
		{
			RE::GFxValue value;
			if (a_card.GetMember(a_name, &value) && value.IsNumber()) {
				return value.GetNumber();
			}
			return std::nullopt;
		}

		std::string Text(const RE::GFxValue& a_card, const char* a_name)
		{
			RE::GFxValue value;
			if (a_card.GetMember(a_name, &value) && value.IsString()) {
				return value.GetString();
			}
			return {};
		}

		std::string FormatNumber(double a_value, bool a_decimals)
		{
			if (!a_decimals || std::abs(a_value - std::round(a_value)) < 0.05) {
				return std::format("{:.0f}", std::floor(a_value + 0.5));
			}
			return std::format("{:.1f}", a_value);
		}

		RE::GFxValue AddField(RE::GFxMovieView& a_movie, RE::GFxValue& a_clip, const char* a_name, int a_depth, double a_y, const char* a_align,
			const std::string& a_html)
		{
			std::array<RE::GFxValue, 6> args;
			args[0].SetString(a_name);
			args[1].SetNumber(a_depth);
			args[2].SetNumber(0.0);
			args[3].SetNumber(a_y);
			args[4].SetNumber(kInfoWidth);
			args[5].SetNumber(30.0);
			RE::GFxValue field;
			a_clip.Invoke("createTextField", &field, args);
			if (!field.IsDisplayObject()) {
				a_clip.GetMember(a_name, &field);
			}
			if (!field.IsDisplayObject()) {
				return {};
			}
			RE::GFxValue value;
			value.SetBoolean(true);
			field.SetMember("embedFonts", value);
			field.SetMember("multiline", value);
			field.SetMember("wordWrap", value);
			field.SetMember("html", value);
			value.SetBoolean(false);
			field.SetMember("selectable", value);
			value.SetString(a_align);
			field.SetMember("autoSize", value);  // grows down to fit, keeps its width
			RE::GFxValue html;
			a_movie.CreateString(&html, a_html.c_str());
			field.SetMember("htmlText", html);
			return field;
		}

		double Height(const RE::GFxValue& a_field)
		{
			RE::GFxValue value;
			return a_field.GetMember("_height", &value) && value.IsNumber() ? value.GetNumber() : 0.0;
		}
	}

	void SetHoldMode(bool a_on)
	{
		holdMode = a_on;  // before the task: a KeepHoldMode task still waiting won't push ours back after this
		OnUIThread([a_on](RE::GFxMovieView& a_movie) {
			std::array<RE::GFxValue, 2> args;
			args[0].SetString(kHoldMode);
			args[1].SetBoolean(a_on);
			if (!a_movie.Invoke("_root.HUDMovieBaseInstance.ShowElements", nullptr, args.data(), static_cast<std::uint32_t>(args.size()))) {
				logs::warn("The HUD has no ShowElements, its item info stays");
			}
		});
		HideRollover(a_on);  // Better Third Person Selection's copy of the crosshair item info
	}

	void KeepHoldMode()
	{
		OnUIThread([](RE::GFxMovieView& a_movie) {
			if (!holdMode.load()) {
				return;  // the hold ended after this was asked
			}
			RE::GFxValue modes;
			if (!a_movie.GetVariable(&modes, "_root.HUDMovieBaseInstance.HUDModes") || !modes.IsArray()) {
				return;
			}
			RE::GFxValue top;
			const auto   count = modes.GetArraySize();
			const bool known = count > 0 && modes.GetElement(count - 1, &top) && top.IsString();
			if (known && std::string_view{ top.GetString() } == kHoldMode) {
				return;
			}
			static bool logged{ false };
			if (!logged) {
				logs::info("HUD mode {} was on top of ours, put ours back over it", known ? top.GetString() : "(none)");
				logged = true;
			}
			std::array<RE::GFxValue, 2> args;
			args[0].SetString(kHoldMode);
			args[1].SetBoolean(true);
			a_movie.Invoke("_root.HUDMovieBaseInstance.ShowElements", nullptr, args.data(), static_cast<std::uint32_t>(args.size()));
		});
	}

	void ShowHint(const std::string& a_text, float a_x, float a_y, float a_size)
	{
		OnUIThread([a_text, a_x, a_y, a_size](RE::GFxMovieView& a_movie) {
			auto field = MakeHint(a_movie);
			if (!field.IsDisplayObject()) {
				return;
			}
			Layout(a_movie, field, a_x, a_y, a_size);
			RE::GFxValue text;
			a_movie.CreateString(&text, a_text.c_str());  // owned by the movie, unlike SetString
			field.SetMember("text", text);
			SetVisible(field, true);
		});
	}

	void HideHint()
	{
		OnUIThread([](RE::GFxMovieView& a_movie) {
			RE::GFxValue field;
			if (a_movie.GetVariable(&field, kHintPath) && field.IsDisplayObject()) {
				SetVisible(field, false);  // gone even if it can't be removed
				field.Invoke("removeTextField");
			}
		});
	}

	void HideRollover(bool a_hide)
	{
		if (rolloverWanted.exchange(a_hide) == a_hide) {
			return;
		}
		if (const auto btps = BTPS::Get()) {
			if (a_hide) {
				btps->HideSelectionWidget(BTPS::kSource);
			} else {
				btps->ShowSelectionWidget(BTPS::kSource);
			}
		}
		// The game only sends the crosshair to the HUD when it changes: asked to send it now. Holding, it arrives emptied
		// (HUDProcessMessage) and the HUD clears its item info; after the hold, the HUD shows what's under the crosshair.
		refreshCrosshair = true;
	}

	void Update()
	{
		if (refreshCrosshair.exchange(false)) {
			// Skyrim's own crosshair publisher (what moreHUD calls after a HUD mode pop): fresh rollover data for the
			// current target to the HUD, moreHUD and Better Third Person Selection (its text hook is inside it)
			if (const auto player = RE::PlayerCharacter::GetSingleton()) {
				player->UpdateCrosshairs();
			}
		}
	}

	// ---- no crosshair item info while holding ----

	// Some HUD setups show the crosshair item info over our hold mode (seen with Immersive HUD + moreHUD + BTPS + Norden
	// UI: the "E Take <name>" box stayed the whole hold). So while we hold, every crosshair message the game sends to the
	// HUD arrives with nothing in it, as if the player looked at nothing: HUDMenu::ProcessMessage (vtable, chains with
	// moreHUD's own hook on it) empties the HUDData's target before the HUD reads it. The HUD's own script (any reskin) and
	// everything wrapping it (moreHUD's widgets, BTPS's copy of the text, Immersive HUD's crosshair) then clear the item
	// info themselves. Nothing in the game's crosshair pick or in any HUD script is changed.
	// (Not the crosshair pick's result: the pick compares with its last target, a cleared one made it send the item
	// again every frame.)
	namespace
	{
		struct HUDProcessMessage
		{
			static RE::UI_MESSAGE_RESULTS thunk(RE::HUDMenu* a_menu, RE::UIMessage& a_message)
			{
				if (holdMode.load() && a_message.type == RE::UI_MESSAGE_TYPE::kUpdate && a_message.data) {
					if (const auto data = skyrim_cast<RE::HUDData*>(a_message.data)) {
						switch (data->type.get()) {
						case RE::HUD_MESSAGE_TYPE::kSetCrosshairTarget:
						case RE::HUD_MESSAGE_TYPE::kSetCrosshairTargetTextOnly:
							data->type = RE::HUD_MESSAGE_TYPE::kSetCrosshairTarget;
							data->crosshairRef = {};
							data->text = "";
							break;
						case RE::HUD_MESSAGE_TYPE::kSetLoadDoorInfo:
							data->show = false;
							break;
						default:
							break;
						}
					}
				}
				return func(a_menu, a_message);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	void InstallCrosshairHook()
	{
		REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE_HUDMenu[0] };
		HUDProcessMessage::func = vtable.write_vfunc(0x04, HUDProcessMessage::thunk);
		logs::info("Hooked HUDMenu::ProcessMessage: no crosshair item info while an item is held");
	}

	// ---- moreHUD's extra item info, in our panel too ----

	// With moreHUD installed, the panel also shows what moreHUD adds to the crosshair info (which is hidden while
	// holding), following moreHUD's own settings (read from its widget in the HUD): value per weight, light / heavy armor,
	// a skill book's skill, a book already read, a known enchantment, the armor's warmth in Survival mode. Computed the
	// way moreHUD does it (its source: AHZTarget.cpp, AHZScaleform.cpp), for the held item.
	namespace
	{
		struct MoreHUDFacts
		{
			std::string weightClass;      // "Light Armor" / "Heavy Armor" (the skill's name)
			std::string bookSkill;        // the skill a skill book raises
			bool        bookRead{ false };
			int         enchantment{ 0 };  // moreHUD's EnchantmentType: 1 known, 2 can't be disenchanted
			int         warmth{ 0 };       // Survival mode only
		};

		bool MoreHUDInstalled()
		{
			static const bool installed = GetModuleHandleW(L"AHZmoreHUDPlugin.dll") != nullptr;
			return installed;
		}

		std::string SkillName(RE::ActorValue a_skill)
		{
			const auto info = RE::ActorValueList::GetActorValueInfo(a_skill);
			const auto name = info ? info->GetFullName() : nullptr;
			return name ? name : "";
		}

		bool DisallowsEnchanting(const RE::BGSKeywordForm* a_form)
		{
			static const auto keyword = RE::TESForm::LookupByID<RE::BGSKeyword>(0x000C27BD);  // MagicDisallowEnchanting
			return a_form && keyword && a_form->HasKeyword(keyword);
		}

		bool Known(const RE::TESForm* a_form)
		{
			return (a_form->formFlags & RE::TESForm::RecordFlags::kKnown) != 0;
		}

		// moreHUD's CAHZTarget::GetIsKnownEnchantment
		int EnchantmentKind(const RE::InventoryEntryData& a_entry)
		{
			const auto object = a_entry.object;
			if (!object->IsWeapon() && !object->IsArmor() && !object->IsAmmo()) {
				return 0;
			}
			const auto enchantable = object->As<RE::TESEnchantableForm>();
			RE::EnchantmentItem* enchantment = enchantable ? enchantable->formEnchanting : nullptr;
			bool                 own = false;  // enchanted by the player (or an extra enchantment): known
			if (a_entry.extraLists) {
				for (const auto list : *a_entry.extraLists) {
					if (const auto extra = list ? list->GetByType<RE::ExtraEnchantment>() : nullptr; extra && extra->enchantment) {
						enchantment = extra->enchantment;
						own = true;
						break;
					}
				}
			}
			if (enchantment) {
				for (const auto candidate : { enchantment, enchantment->data.baseEnchantment }) {
					if (!candidate) {
						continue;
					}
					if (Known(candidate)) {
						return DisallowsEnchanting(candidate) ? 2 : 1;
					}
					if (DisallowsEnchanting(candidate)) {
						return 2;
					}
				}
			}
			if (own) {
				return 1;
			}
			return enchantable && DisallowsEnchanting(object->As<RE::BGSKeywordForm>()) ? 2 : 0;
		}

		bool SurvivalMode()
		{
			const auto objects = RE::BGSDefaultObjectManager::GetSingleton();
			const auto global = objects ? objects->GetObject<RE::TESGlobal>(RE::DefaultObjectID::kSurvivalModeEnabled) : nullptr;
			return global && *global && (*global)->value == 1.0f;
		}

		MoreHUDFacts FactsFor(const RE::InventoryEntryData& a_entry)
		{
			MoreHUDFacts facts;
			const auto   object = a_entry.object;
			if (const auto armor = object->As<RE::TESObjectARMO>()) {
				switch (armor->GetArmorType()) {
				case RE::BIPED_MODEL::ArmorType::kLightArmor:
					facts.weightClass = SkillName(RE::ActorValue::kLightArmor);
					break;
				case RE::BIPED_MODEL::ArmorType::kHeavyArmor:
					facts.weightClass = SkillName(RE::ActorValue::kHeavyArmor);
					break;
				default:
					break;
				}
				if (SurvivalMode()) {
					// the game's own warmth rating of an armor piece (moreHUD's offsets)
					using Warmth = float (*)(RE::TESForm*);
					static REL::Relocation<Warmth> warmth{ RELOCATION_ID(25833, 26393) };
					facts.warmth = static_cast<int>(std::lround(warmth(armor)));
				}
			}
			if (const auto book = object->As<RE::TESObjectBOOK>()) {
				facts.bookRead = book->IsRead();
				if (!book->TeachesSpell() && book->TeachesSkill()) {
					facts.bookSkill = SkillName(book->GetSkill());
				}
			}
			facts.enchantment = EnchantmentKind(a_entry);
			return facts;
		}

		// what moreHUD shows (its settings live in its widget's script)
		struct MoreHUDShows
		{
			bool        valueToWeight{ false };
			bool        weightClass{ false };
			bool        bookSkill{ false };
			bool        bookRead{ false };
			bool        enchantment{ false };
			bool        warmth{ false };
			std::string valueToWeightLabel;
			std::string warmthLabel;
		};

		std::optional<MoreHUDShows> ReadMoreHUD(RE::GFxMovieView& a_movie)
		{
			RE::GFxValue widget;
			if (!a_movie.GetVariable(&widget, "_root.AHZWidgetContainer.AHZWidget") || !widget.IsObject()) {
				return std::nullopt;
			}
			const auto flag = [&](const char* a_name) {
				RE::GFxValue value;
				return widget.GetMember(a_name, &value) && value.IsBool() && value.GetBool();
			};
			const auto label = [&](const char* a_field, const char* a_fallback) {
				RE::GFxValue field;
				RE::GFxValue text;
				if (widget.GetMember(a_field, &field) && field.IsDisplayObject() && field.GetMember("text", &text) && text.IsString() &&
					*text.GetString()) {
					return std::string{ text.GetString() };
				}
				return std::string{ a_fallback };
			};
			MoreHUDShows shows;
			shows.valueToWeight = flag("showValueToWeight");
			shows.weightClass = flag("showWeightClass");
			shows.bookSkill = flag("showBookSkill");
			shows.bookRead = flag("showBooksRead");
			shows.enchantment = flag("showknownEnchantment");
			shows.warmth = flag("showTargetWarmth");
			shows.valueToWeightLabel = label("WVTranslated", "V/W");
			shows.warmthLabel = label("WarmthTranslated", "WARMTH");
			return shows;
		}

		// value per weight, written like moreHUD does: 2 decimals, then "%.1g" below 1, else whole (from the item's real
		// numbers; moreHUD reads them back from the HUD's rounded text, so a 0.25 weight can differ a little)
		std::string ValueToWeight(double a_weight, double a_value)
		{
			const double weight = a_weight;
			const double value = a_value;
			if (weight <= 0.0 || value <= 0.0) {
				return {};
			}
			const double ratio = std::round(value / weight * 100.0) / 100.0;
			char         text[64];
			std::snprintf(text, sizeof(text), ratio < 1.0 ? "%.1g" : "%.0f", ratio);
			return text;
		}

		// upper case in any language (moreHUD shows these in capitals)
		std::string Upper(const std::string& a_text)
		{
			const int length = MultiByteToWideChar(CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), nullptr, 0);
			if (length <= 0) {
				return a_text;
			}
			std::wstring wide(static_cast<std::size_t>(length), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), wide.data(), length);
			CharUpperBuffW(wide.data(), static_cast<DWORD>(wide.size()));
			const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, nullptr, 0, nullptr, nullptr);
			std::string out(static_cast<std::size_t>(std::max(size, 0)), '\0');
			WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, out.data(), size, nullptr, nullptr);
			return out;
		}
	}

	void ShowItemInfo(std::shared_ptr<RE::InventoryEntryData> a_entry, const std::string& a_name, const ItemInfoLayout& a_layout)
	{
		if (!a_entry || !a_entry->object) {
			return;
		}
		// the labels in the menu's language, read here (the UI task runs later)
		const std::string damageLabel = Lang::T("DAMAGE");
		const std::string armorLabel = Lang::T("ARMOR");
		const std::string weightLabel = Lang::T("WEIGHT");
		const std::string valueLabel = Lang::T("VALUE");
		const std::string readLabel = Lang::T("Already read");
		const std::string knownLabel = Lang::T("Known enchantment");
		const std::string noDisenchantLabel = Lang::T("Can't be disenchanted");
		const auto        facts = MoreHUDInstalled() ? std::optional<MoreHUDFacts>{ FactsFor(*a_entry) } : std::nullopt;
		OnUIThread([a_entry, a_name, a_layout, damageLabel, armorLabel, weightLabel, valueLabel, readLabel, knownLabel, noDisenchantLabel,
					   facts](RE::GFxMovieView& a_movie) {
			// the inventory's own item card data for it
			RE::ItemCard card(&a_movie);
			card.SetItem(a_entry.get(), true);
			if (!card.obj.IsObject()) {
				RemoveInfo(a_movie);
				return;
			}
			const auto type = Number(card.obj, "type").value_or(0.0);
			std::string name = Text(card.obj, "name");
			if (name.empty()) {
				name = a_name;
			}

			const char* align = a_layout.right ? "right" : "left";
			const auto  stat = [](const std::string& a_label, const std::string& a_value) {
				return std::format("<font face='$EverywhereMediumFont' size='15' color='#9A9A9A'>{}</font> "
								   "<font face='$EverywhereMediumFont' size='24' color='#FFFFFF'>{}</font>",
					Escaped(a_label), a_value);
			};
			std::vector<std::string> stats;
			if (const auto damage = Number(card.obj, "damage"); damage && static_cast<int>(type) == kCardWeapon) {
				stats.push_back(stat(damageLabel, FormatNumber(*damage, false)));
			}
			if (const auto armor = Number(card.obj, "armor"); armor && static_cast<int>(type) == kCardArmor) {
				stats.push_back(stat(armorLabel, FormatNumber(*armor, false)));
			}
			const auto weightNumber = Number(card.obj, "weight");
			const auto valueNumber = Number(card.obj, "value");
			const auto weightText = weightNumber ? FormatNumber(*weightNumber, true) : std::string{};
			const auto valueText = valueNumber ? FormatNumber(*valueNumber, false) : std::string{};
			if (weightNumber) {
				stats.push_back(stat(weightLabel, weightText));
			}
			if (valueNumber) {
				stats.push_back(stat(valueLabel, valueText));
			}
			// moreHUD's extras, as far as its settings show them
			std::vector<std::string> notes;  // a gray line under the numbers
			if (const auto more = facts ? ReadMoreHUD(a_movie) : std::nullopt) {
				if (more->valueToWeight && weightNumber && valueNumber) {
					if (const auto ratio = ValueToWeight(*weightNumber, *valueNumber); !ratio.empty()) {
						stats.push_back(stat(more->valueToWeightLabel, ratio));
					}
				}
				if (more->warmth && facts->warmth > 0) {
					stats.push_back(stat(more->warmthLabel, std::to_string(facts->warmth)));
				}
				if (more->weightClass && !facts->weightClass.empty()) {
					notes.push_back(Upper(facts->weightClass));
				}
				if (more->bookSkill && !facts->bookSkill.empty()) {
					notes.push_back(Upper(facts->bookSkill));
				}
				if (more->bookRead && facts->bookRead) {
					notes.push_back(Upper(readLabel));
				}
				if (more->enchantment && facts->enchantment == 1) {
					notes.push_back(Upper(knownLabel));
				} else if (more->enchantment && facts->enchantment == 2) {
					notes.push_back(Upper(noDisenchantLabel));
				}
			}
			std::string statsHtml;
			for (const auto& line : stats) {
				statsHtml += (statsHtml.empty() ? "" : "&nbsp;&nbsp;&nbsp;&nbsp;") + line;
			}
			std::string notesHtml;
			for (const auto& note : notes) {
				notesHtml += (notesHtml.empty() ? "" : "&nbsp;&nbsp;&nbsp;&nbsp;") + Escaped(note);
			}
			// enchantment / potion effects (already the card's html), else a book's or item's description
			std::string effects = Text(card.obj, "effects");
			if (effects.empty()) {
				effects = Text(card.obj, "description");
			}

			RE::GFxValue root;
			if (!a_movie.GetVariable(&root, "_root") || !root.IsObject()) {
				return;
			}
			auto clip = InfoClip(a_movie, root);
			if (!clip.IsDisplayObject()) {
				logs::warn("Couldn't add the item info to the HUD");
				return;
			}

			const auto nameField = AddField(a_movie, clip, "NameText", 1, 0.0, align,
				std::format("<p align='{}'><font face='$EverywhereMediumFont' size='28' color='#FFFFFF'>{}</font></p>", align, Escaped(name)));
			double y = Height(nameField) + 6.0;
			// a thin line under the name, like the inventory's card
			{
				std::array<RE::GFxValue, 3> style;
				style[0].SetNumber(1.0);
				style[1].SetNumber(0xFFFFFF);
				style[2].SetNumber(55.0);
				clip.Invoke("lineStyle", nullptr, style);
				std::array<RE::GFxValue, 2> point;
				point[0].SetNumber(a_layout.right ? kInfoWidth * 0.25 : 0.0);
				point[1].SetNumber(y);
				clip.Invoke("moveTo", nullptr, point);
				point[0].SetNumber(a_layout.right ? kInfoWidth : kInfoWidth * 0.75);
				clip.Invoke("lineTo", nullptr, point);
			}
			y += 8.0;
			if (!statsHtml.empty()) {
				const auto field = AddField(a_movie, clip, "StatsText", 2, y, align, std::format("<p align='{}'>{}</p>", align, statsHtml));
				y += Height(field) + 4.0;
			}
			if (!notesHtml.empty()) {
				const auto field = AddField(a_movie, clip, "NotesText", 4, y, align,
					std::format("<p align='{}'><font face='$EverywhereMediumFont' size='15' color='#9A9A9A'>{}</font></p>", align, notesHtml));
				y += Height(field) + 4.0;
			}
			if (!effects.empty()) {
				const auto field = AddField(a_movie, clip, "EffectsText", 3, y, align,
					std::format("<p align='{}'><font face='$EverywhereMediumFont' size='18' color='#D8D8D8'>{}</font></p>", align, effects));
				y += Height(field);
			}
			AddShadow(a_movie, clip);

			// placed at its side of the screen, scaled
			const auto   rect = a_movie.GetVisibleFrameRect();
			const double scale = std::clamp(a_layout.size, 0.3f, 3.0f);
			const double width = kInfoWidth * scale;
			const double height = y * scale;
			RE::GFxValue value;
			value.SetNumber(scale * 100.0);
			clip.SetMember("_xscale", value);
			clip.SetMember("_yscale", value);
			value.SetNumber(a_layout.right ? rect.right - kInfoMargin - width : rect.left + kInfoMargin);
			clip.SetMember("_x", value);
			const double top = std::clamp(a_layout.y, 0.0f, 100.0f) / 100.0;
			value.SetNumber(rect.top + kInfoMargin * 0.5 + (rect.bottom - rect.top - kInfoMargin - height) * top);
			clip.SetMember("_y", value);
		});
	}

	void HideItemInfo()
	{
		OnUIThread([](RE::GFxMovieView& a_movie) { RemoveInfo(a_movie); });
	}
}
