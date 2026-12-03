#include "Menu.h"

#include <atomic>
#include <chrono>

#include "HUD.h"
#include "Inspect.h"
#include "Keys.h"
#include "Lang.h"
#include "QuickLoot.h"
#include "Seen.h"
#include "Settings.h"
#include "StoreDisplay.h"

// third party header: keep its warnings out of our build
#pragma warning(push, 0)
#define _SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING
#include "SKSEMenuFramework.h"
#pragma warning(pop)

namespace Menu
{
	namespace
	{
		namespace ImGui = ImGuiMCP;
		using Lang::T;

		// Changes are written to the INI soon after they're made: a captured key right away, a slider once it rests for
		// kSaveDelay, anything left when the menu closes. (Saved only on the framework's close event before, a mod user's
		// changed keys were lost.)
		std::atomic<bool>                     dirty{ false };
		std::atomic<bool>                     saveNow{ false };  // set from the input thread by a key capture
		std::chrono::steady_clock::time_point lastChange;         // render thread only
		constexpr auto                        kSaveDelay = std::chrono::milliseconds(750);

		void MarkChanged()
		{
			dirty = true;
			lastChange = std::chrono::steady_clock::now();
		}

		// render thread: writes the settings when a change is due (a_force: whatever is pending, e.g. the menu closes)
		void SaveIfDue(bool a_force)
		{
			if (!dirty || (!a_force && !saveNow && std::chrono::steady_clock::now() - lastChange < kSaveDelay) || !dirty.exchange(false)) {
				return;
			}
			saveNow = false;
			Settings::Save();  // logs where it went
		}

		// key capture: the setting waiting for a key press, and whether it takes gamepad buttons
		int* capturing{ nullptr };
		bool captureGamepad{ false };

		// the names the menu entries were registered with, and a pending switch to the current language's names
		std::string sectionName;
		std::string settingsName;
		std::string languagesName;
		bool        renamePending{ false };

		// Newer framework versions can rename their entries (not in our copy of its header). False if the installed
		// framework can't: then the new names show after the next game start.
		bool RenameSection(const std::string& a_path, const std::string& a_newName)
		{
			using func_t = bool (*)(const char*, const char*);
			static const auto func = GetMenuFrameworkFunction<func_t>("RenameSection");
			return func && func(a_path.c_str(), a_newName.c_str());
		}

		// a translated label with an ID that stays the same in every language
		std::string Label(const char* a_english)
		{
			return std::format("{}##{}", T(a_english), a_english);
		}

		void Changed(bool a_changed)
		{
			if (a_changed) {
				MarkChanged();
			}
		}

		void Help(const char* a_english)
		{
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("%s", T(a_english));
			}
		}

		void Header(const char* a_english)
		{
			ImGui::SeparatorText(T(a_english));
		}

		// a settings group that opens on a click (closed at first); true = open, its settings follow
		bool Section(const char* a_english)
		{
			return ImGui::CollapsingHeader(Label(a_english).c_str());
		}

		void Checkbox(const char* a_english, bool& a_value, const char* a_help = nullptr)
		{
			Changed(ImGui::Checkbox(Label(a_english).c_str(), &a_value));
			if (a_help) {
				Help(a_help);
			}
		}

		void Slider(const char* a_english, float& a_value, Settings::Range a_range, const char* a_format, const char* a_help = nullptr)
		{
			Changed(ImGui::SliderFloat(Label(a_english).c_str(), &a_value, a_range.min, a_range.max, a_format));
			a_value = std::clamp(a_value, a_range.min, a_range.max);
			if (a_help) {
				Help(a_help);
			}
		}

		void KeyButton(const char* a_id, int& a_code, bool a_gamepad)
		{
			const bool waiting = capturing == &a_code;
			const auto label = std::format("{}##{}", waiting ? std::string(T("Press a key...")) : Keys::Name(a_code), a_id);
			if (ImGui::Button(label.c_str(), ImGui::ImVec2(150.0f, 0.0f))) {
				capturing = waiting ? nullptr : &a_code;
				captureGamepad = a_gamepad;
			}
			Help(a_gamepad ? "Click, then press a gamepad button. Esc cancels." : "Click, then press a key or mouse button. Esc cancels.");
		}

		// The hint and the item info on screen while their sliders move: they stay (also with the menu closed, in case the
		// HUD is hidden behind the menu) until the button is pressed again or an item is picked up
		struct Shown
		{
			std::string text;
			bool        hint{ false };
			float       hintX{ -1.0f };
			float       hintY{ -1.0f };
			float       hintSize{ -1.0f };
			bool        info{ false };
			int         infoSide{ -1 };
			float       infoY{ -1.0f };
			float       infoSize{ -1.0f };
			int         language{ -1 };
			bool operator==(const Shown&) const = default;
		};
		Shown shown;
		bool  previewOn{ false };

		void StopPreview()
		{
			previewOn = false;
			HUD::HideHint();
			Inspect::PreviewItemInfo(false);
		}

		void Preview(const Settings::Values& a_values)
		{
			if (!a_values.showHint && !a_values.showItemInfo) {
				if (previewOn) {
					StopPreview();
				}
				return;
			}
			if (ImGui::Button(Label(previewOn ? "Hide them" : "Show the hint and item info on screen").c_str())) {
				if (previewOn) {
					StopPreview();
				} else {
					previewOn = true;
					shown = {};  // shown below
				}
			}
			Help("Shows them now with an example item, so you can see where the sliders put them. They stay until you press the button again.");
			if (!previewOn) {
				return;
			}
			const auto text = Inspect::PreviewHintText();
			if (!text) {
				previewOn = false;  // an item is held: its own are on screen
				return;
			}
			const Shown now{ *text, a_values.showHint, a_values.hintX, a_values.hintY, a_values.hintSize, a_values.showItemInfo, a_values.itemInfoSide,
				a_values.itemInfoY, a_values.itemInfoSize, Lang::Current() };
			if (now == shown) {
				return;
			}
			if (now.hint) {
				HUD::ShowHint(*text, a_values.hintX, a_values.hintY, a_values.hintSize);
			} else {
				HUD::HideHint();
			}
			if (now.info != shown.info || now.infoSide != shown.infoSide || now.infoY != shown.infoY || now.infoSize != shown.infoSize ||
				now.language != shown.language) {
				Inspect::PreviewItemInfo(now.info);
			}
			shown = now;
		}

		void KeyRow(const char* a_english, const char* a_id, int& a_keyboard, int& a_gamepad)
		{
			ImGui::Text("%s", T(a_english));
			ImGui::SameLine(190.0f);
			KeyButton(std::format("{}_kb", a_id).c_str(), a_keyboard, false);
			ImGui::SameLine();
			KeyButton(std::format("{}_pad", a_id).c_str(), a_gamepad, true);
		}

		void __stdcall RenderSettings()
		{
			SaveIfDue(false);
			auto& v = Settings::Edit();

			if (Section("General")) {
				Checkbox("Enabled", v.enabled, "Items you take from the world go to your hand first.");
				Checkbox("Show it every time", v.alwaysInspect,
					"Off: you look at each kind of item only the first time you take it in this playthrough.\n"
					"After that it goes straight into the inventory like in the normal game.\n"
					"On: every item you take goes to your hand first.");
				if (!v.alwaysInspect) {
					ImGui::Indent();
					const auto count = Seen::Count();
					const auto seen = std::vformat(T("Already looked at in this playthrough: {} kinds of items"), std::make_format_args(count));
					ImGui::Text("%s", seen.c_str());
					ImGui::SameLine();
					if (ImGui::Button(Label("Forget them").c_str())) {
						Seen::Clear();
					}
					Help("Every kind of item shows up in your hand again the next time you take it.");
					ImGui::Unindent();
				}
				Checkbox("Only in 1st person", v.firstPersonOnly,
					"Items go to your hand only when you are in 1st person.\nIn 3rd person you take them like in the normal game.");
				Checkbox("Only unique items", v.uniqueOnly,
					"Only quest items, enchanted items, Daedric artifacts and Daedric weapons go to your hand.\n"
					"Other items are picked up as usual. Scrolling up in the inventory still works for everything.");
				Checkbox("Scroll up on an item in the inventory to take it in your hand", v.inventoryInspect,
					"Instead of the zoomed preview, the inventory closes and you hold the item.\nPutting it away opens the inventory again.");
				Checkbox("Look at items you steal too", v.inspectStolen,
					"On: stolen items go to your hand first as well. It only counts as stealing when you put the item\n"
					"in your backpack; putting it back is no crime.\nOff: stealing works like in the normal game.");
				if (StoreDisplay::Installed()) {
					Checkbox("Buy store items when you put them in the backpack", v.buyStoreItems,
						"With Purchaseable Store-Display-Items: an item for sale goes to your hand like any other.\n"
						"Putting it in the backpack asks you to buy it, with that mod's own message box and price;\n"
						"if you don't buy it, it is put back.\nOff: that mod asks right away, as usual.");
				}
				Checkbox("Telekinesis", v.telekinesis,
					"The item floats over your hand with the Telekinesis spell's hand effect,\nand your fingers move while you turn it.");
				if (v.telekinesis) {
					ImGui::Indent();
					Slider("Effect size", v.telekinesisSize, Settings::kEffectSize, "%.1f", "Size of the telekinesis effect on the hand. 1 = like the spell.");
					Checkbox("Hand light", v.telekinesisLight, "The spell's orange light around the hand.");
					Checkbox("Sound", v.telekinesisSound, "The telekinesis grab sound when you pick the item up, put it in the backpack or put it back.");
					ImGui::Unindent();
				}
				Checkbox("Item sound", v.itemSound, "The item's own pickup sound when it reaches your hand.");
				Checkbox("Everyone waits for you", v.worldWaits,
					"While you hold an item nobody talks to you, attacks you or can hurt you:\npeople pause what they are doing until you put the item away.");
				Checkbox("Fade to black when the camera switches", v.fadeTransition,
					"From 3rd person: a short fade to black hides the switch to 1st person and back.");
				if (v.fadeTransition) {
					ImGui::Indent();
					Slider("Fade length", v.fadeTime, Settings::kFadeTime, "%.2f s", "Seconds to black; coming back from black takes a bit longer.");
					ImGui::Unindent();
				}
				ImGui::TextDisabled("%s", T("Weapons and bows are held by the grip; the mouse turns the hand. Other items float over the hand."));
			}

			if (Section("On screen")) {
				Checkbox("Show the key hint", v.showHint, "The keys to put the item away or back, on screen while you hold it.");
				if (v.showHint) {
					ImGui::Indent();
					Slider("Hint left / right", v.hintX, Settings::kHintPosition, "%.0f %%", "Where the hint is: 0 = at the left edge, 100 = at the right edge.");
					Slider("Hint up / down", v.hintY, Settings::kHintPosition, "%.0f %%", "Where the hint is: 0 = at the top, 100 = at the bottom.");
					Slider("Hint size", v.hintSize, Settings::kHintSize, "%.0f", "Font size of the hint.");
					ImGui::Unindent();
				}
				Checkbox("Show the item info", v.showItemInfo,
					"The item's name and stats (damage or armor, weight, value, enchantment) at the side of the screen\n"
					"while you hold it, like the inventory shows them.");
				if (v.showItemInfo) {
					ImGui::Indent();
					Changed(ImGui::RadioButton(Label("Left side").c_str(), &v.itemInfoSide, 0));
					ImGui::SameLine();
					Changed(ImGui::RadioButton(Label("Right side").c_str(), &v.itemInfoSide, 1));
					Slider("Item info up / down", v.itemInfoY, Settings::kHintPosition, "%.0f %%", "Where the item info is: 0 = at the top, 100 = at the bottom.");
					Slider("Item info size", v.itemInfoSize, Settings::kItemInfoSize, "%.2f", "Size of the item info. 1 = normal.");
					ImGui::Unindent();
				}
				Preview(v);
			}

			if (Section("Normal pickup for")) {
				Checkbox("Gold", v.skipGold);
				Checkbox("Arrows and bolts", v.skipAmmo);
				Checkbox("Keys", v.skipKeys, "Keys go straight into the inventory, like in the normal game.");
				Checkbox("Weapons", v.skipWeapons, "Swords, axes, bows... go straight into the inventory, like in the normal game.");
				Checkbox("Armor and clothes", v.skipArmor, "Armor, clothes and jewelry go straight into the inventory, like in the normal game.");
				Checkbox("Harvested plants", v.skipHarvest, "Ingredients from plants, mushrooms, nests... go straight into the inventory, like in the normal game.");
			}

			if (Section("QuickLoot")) {
				Checkbox("Items taken with QuickLoot go to your hand", v.quickLoot,
					"When you take an item from a container or a body with QuickLoot's \"Take\", your character searches it first\n"
					"and then holds the item like any other. Put it in the backpack to take it, or put it back into the container.\n"
					"\"Take All\" and \"Equip\" / \"Use\" work as usual.");
				if (v.quickLoot) {
					ImGui::Indent();
					Slider("Search animation", v.searchTime, Settings::kSearchTime, "%.2f s",
						"Seconds your character searches the container first (the game's own searching animation).\n"
						"Only in 3rd person, 0 = no animation.");
					Slider("Search again (same container)", v.searchAgainTime, Settings::kSearchTime, "%.2f s",
						"Seconds of searching when you take another item from the container you just searched:\n"
						"a quick reach in. Until you look at another container. 0 = no animation.");
					Checkbox("Only big chests", v.bigChestsOnly,
						"Only items from real chests (wooden, noble, Dwemer, Falmer, ruins chests) go to your hand.\n"
						"Barrels, sacks, urns, drawers, wardrobes and bodies work as usual.");
					if (!v.bigChestsOnly) {
						Checkbox("Also from bodies", v.lootBodies,
							"Items you take from dead bodies (and corpses lying around) go to your hand too.\n"
							"Off: those are taken as usual.");
					}
					ImGui::Unindent();
				}
				if (!QuickLoot::Installed()) {
					ImGui::TextDisabled("%s", T("QuickLoot IE isn't installed: this has no effect."));
				}
			}

			if (Section("Controls")) {
				ImGui::Text(" ");
				ImGui::SameLine(190.0f);
				ImGui::Text("%s", T("Keyboard / mouse"));
				ImGui::SameLine(190.0f + 158.0f);
				ImGui::Text("%s", T("Gamepad"));
				KeyRow("Put in backpack", "store", v.storeKey, v.storeGamepadKey);
				KeyRow("Put back", "putback", v.putBackKey, v.putBackGamepadKey);
				KeyRow("Look around (hold)", "look", v.lookKey, v.lookGamepadKey);
				KeyRow("Switch view", "switchview", v.switchViewKey, v.switchViewGamepadKey);
				if (v.equipWeapons) {
					KeyRow("Equip weapon", "equip", v.equipKey, v.equipGamepadKey);
				}
				if (v.holdKeyToInspect) {
					KeyRow("Inspect key (hold)", "inspect", v.inspectKey, v.inspectGamepadKey);
				}
				Checkbox("Hold a key to inspect", v.holdKeyToInspect,
					"On: an item goes to your hand only if you hold the inspect key while you press Activate\n"
					"(picking up, harvesting, QuickLoot's Take). A normal press picks it up as usual.");
				Slider("Mouse speed", v.mouseSensitivity, Settings::kSensitivity, "%.2f", "How fast moving the mouse turns the item.");
				Slider("Gamepad speed", v.gamepadSensitivity, Settings::kSensitivity, "%.2f", "How fast the right stick turns the item.");
				Checkbox("Invert up / down", v.invertY);
				Checkbox("Invert looking up / down", v.invertLookY);
				ImGui::TextDisabled("%s", T("The mouse wheel brings the item closer or moves it farther away.\n"
											"Hold the look key to turn your head; the hand and the item stay where they are.\n"
											"Let go and your head turns back to the item."));
			}

			if (Section("Hand position (game units from your eyes)")) {
				Slider("Right", v.holdRight, Settings::kHoldRight, "%.1f", "Game units to the right of your eyes.");
				Slider("Forward", v.holdForward, Settings::kHoldForward, "%.1f", "Game units in front of your eyes.");
				Slider("Up", v.holdUp, Settings::kHoldUp, "%.1f", "Game units above (negative: below) your eyes.");
				Slider("Height above the hand", v.holdHeight, Settings::kHoldHeight, "%.1f", "How far the item floats above your palm.");
			}

			if (Section("Item position")) {
				Slider("Item right", v.itemRight, Settings::kItemOffset, "%.1f", "Moves the item to the right (+) or left (-) of its place over the hand.");
				Slider("Item forward", v.itemForward, Settings::kItemOffset, "%.1f", "Moves the item away from you (+) or closer (-).");
				Slider("Item up", v.itemUp, Settings::kItemOffset, "%.1f", "Moves the item up (+) or down (-).");
				Slider("Item size", v.itemScale, Settings::kItemScale, "%.2f",
					"Items (not weapons) are shown this much bigger or smaller in your hand.");
			}

			if (Section("Hand rotation (degrees)")) {
				Slider("Turn", v.handTurn, Settings::kHandAngle, "%.0f", "Turns the hand to the right (+) or left (-).");
				Slider("Tilt", v.handTilt, Settings::kHandAngle, "%.0f", "Tilts the fingers up (+) or down (-).");
				Slider("Roll", v.handRoll, Settings::kHandAngle, "%.0f", "Rolls the palm around the fingers.");
			}

			if (Section("Weapons (held by the grip)")) {
				Checkbox("Use weapons right away", v.equipWeapons,
					"Press the equip key while you hold a weapon: it goes into your inventory, is equipped and drawn,\n"
					"and your hand goes over to the normal weapon hold.");
				Slider("Weapon hand right", v.weaponRight, Settings::kHoldRight, "%.1f", "Game units to the right of your eyes.");
				Slider("Weapon hand forward", v.weaponForward, Settings::kHoldForward, "%.1f", "Game units in front of your eyes.");
				Slider("Weapon hand up", v.weaponUp, Settings::kHoldUp, "%.1f", "Game units above (negative: below) your eyes.");
				Slider("Blade lean left", v.weaponLeanLeft, Settings::kHandAngle, "%.0f", "Degrees the blade tips to the left (-: right) from straight up.");
				Slider("Blade lean forward", v.weaponLeanForward, Settings::kHandAngle, "%.0f", "Degrees the blade tips away from you (-: towards you).");
				Slider("Blade roll", v.weaponRoll, Settings::kHandAngle, "%.0f", "Turns the weapon around the blade.");
				Slider("Hand along the handle (one-handed)", v.gripSlide, Settings::kGripSlide, "%.1f",
					"Slides your hand along the weapon's handle: + towards the pommel, - towards the blade.\n"
					"For weapons your hand holds at the wrong place, e.g. at the crossguard.");
				Slider("Hand along the handle (two-handed)", v.twoHandedGripSlide, Settings::kGripSlide, "%.1f",
					"The same for greatswords, battleaxes and warhammers: their long handles sit differently in the fist.");
				Slider("Turn in the hand", v.gripTurn, Settings::kHandAngle, "%.0f", "Turns the weapon around its blade inside your fist, in degrees.");
				Slider("Tilt in the hand", v.gripTilt, Settings::kGripAngle, "%.0f", "Tilts the weapon inside your fist, in degrees.");
			}

			if (Section("Bows and crossbows")) {
				Slider("Bow hand right", v.bowRight, Settings::kHoldRight, "%.1f", "Game units to the right of your eyes.");
				Slider("Bow hand forward", v.bowForward, Settings::kHoldForward, "%.1f",
					"Game units in front of your eyes. Your arm reaches about 36, further it stays stretched.");
				Slider("Bow hand up", v.bowUp, Settings::kHoldUp, "%.1f", "Game units above (negative: below) your eyes.");
				Slider("Bow lean left", v.bowLeanLeft, Settings::kHandAngle, "%.0f", "Degrees the bow tips to the left (-: right) from straight up.");
				Slider("Bow lean forward", v.bowLeanForward, Settings::kHandAngle, "%.0f", "Degrees the bow tips away from you (-: towards you).");
			}

			if (Section("Third person")) {
				Checkbox("Stay in third person", v.thirdPerson,
					"In 3rd person the camera moves in over your shoulder instead of switching to 1st person,\n"
					"and you see your hand put the item away.");
				if (v.thirdPerson) {
					ImGui::Indent();
					Slider("Camera right", v.cameraRight, Settings::kCameraSide, "%.1f", "Game units the camera is to the right of your eyes.");
					Slider("Camera back", v.cameraBack, Settings::kCameraBack, "%.1f", "Game units the camera is behind your eyes.");
					Slider("Camera up", v.cameraUp, Settings::kCameraUp, "%.1f", "Game units the camera is above (negative: below) your eyes.");
					Slider("Camera move time", v.cameraTime, Settings::kTime, "%.2f s", "Seconds the camera takes to fly in and back.");
					Checkbox("Stand still while holding", v.standStill,
						"Your character goes back to standing and holds still while looking at the item,\n"
						"instead of playing idle animations.");
					Checkbox("Look at the item", v.headLook, "Your character's head turns to look at the item in the hand.");
					Slider("Hand right (3rd person)", v.bodyHoldRight, Settings::kHoldRight, "%.1f", "Game units to the right of your eyes.");
					Slider("Hand forward (3rd person)", v.bodyHoldForward, Settings::kHoldForward, "%.1f", "Game units in front of your eyes.");
					Slider("Hand up (3rd person)", v.bodyHoldUp, Settings::kBodyHoldUp, "%.1f", "Game units above (negative: below) your eyes.");
					Slider("Item size (3rd person)", v.bodyItemScale, Settings::kItemScale, "%.2f", "Items (not weapons) are shown this much smaller in 3rd person.");
					Slider("Item right (3rd person)", v.bodyItemRight, Settings::kItemOffset, "%.1f", "Moves the item to the right (-: left) as the camera sees it.");
					Slider("Item forward (3rd person)", v.bodyItemForward, Settings::kItemOffset, "%.1f", "Moves the item away from the camera (-: towards it).");
					Slider("Item up (3rd person)", v.bodyItemUp, Settings::kItemOffset, "%.1f", "Moves the item up (-: down) as the camera sees it.");
					Slider("One-handed: hand along the handle (3rd person)", v.bodyGripSlide, Settings::kGripSlide, "%.1f",
						"Slides your hand along the weapon's handle: + towards the pommel, - towards the blade.\n"
						"For weapons your hand holds at the wrong place, e.g. at the crossguard.");
					Slider("Two-handed: hand along the handle (3rd person)", v.bodyTwoHandedGripSlide, Settings::kGripSlide, "%.1f",
						"The same for greatswords, battleaxes and warhammers: their long handles sit differently in the fist.");
					Slider("Weapon: turn in the hand (3rd person)", v.bodyGripTurn, Settings::kHandAngle, "%.0f", "Turns the weapon around its blade inside your fist, in degrees.");
					Slider("Weapon: tilt in the hand (3rd person)", v.bodyGripTilt, Settings::kGripAngle, "%.0f", "Tilts the weapon inside your fist, in degrees.");
					ImGui::Unindent();
				}
				Slider("Wait for the pickup animation", v.animationWait, Settings::kWait, "%.2f s",
					"Seconds a pickup in 3rd person waits, so the pickup animation of Immersive Interactions\n"
					"plays first. Only when that mod is installed, 0 = don't wait.");
			}

			ImGui::Spacing();
			if (ImGui::Button(Label("Reset to defaults").c_str())) {
				const int language = v.language;  // the language is set on its own page
				v = Settings::Values{};
				v.language = language;
				MarkChanged();
			}
		}

		void __stdcall RenderLanguages()
		{
			SaveIfDue(false);
			auto& v = Settings::Edit();
			Header("Language");
			int choice = v.language;
			bool changed = ImGui::RadioButton(Label("Automatic (game language)").c_str(), &choice, Lang::kAuto);
			for (int language = 1; language <= Lang::kCount; ++language) {
				changed |= ImGui::RadioButton(Lang::NativeName(language), &choice, language);
			}
			if (changed && choice != v.language) {
				v.language = choice;
				Lang::Set(choice);
				MarkChanged();
				renamePending = true;  // the menu entries get their new names before the next frame
			}
			ImGui::Spacing();
			ImGui::TextWrapped("%s", T("The key hint on screen uses the game's own font: with a language the game isn't set to, some letters may be missing there."));
			// in English on purpose: without these glyphs a translation of it couldn't be read
			ImGui::TextDisabled("Polish, Russian, Japanese and Chinese need their characters turned on in SKSE Menu Framework:\n"
								"Options > Open Settings > Character Glyphs.");
		}

		// the menu entries in the current language: pages first (their path still uses the old section name), then the section
		void ApplyNames()
		{
			const std::string section = T("Item Inspection");
			const std::string settings = T("Settings");
			const std::string languages = T("Languages");
			bool ok = true;
			if (settings != settingsName) {
				ok &= RenameSection(sectionName + "/" + settingsName, settings);
			}
			if (ok && languages != languagesName) {
				ok &= RenameSection(sectionName + "/" + languagesName, languages);
			}
			if (ok && section != sectionName) {
				ok &= RenameSection(sectionName, section);
			}
			if (!ok) {
				logs::info("This SKSE Menu Framework can't rename its entries: the new names show after the next game start");
				return;
			}
			sectionName = section;
			settingsName = settings;
			languagesName = languages;
			SKSEMenuFramework::SetSection(sectionName);
		}

		// key capture for the key buttons; true = the game doesn't get this input
		bool __stdcall OnInput(RE::InputEvent* a_event)
		{
			if (!capturing) {
				return false;
			}
			for (auto event = a_event; event; event = event->next) {
				const auto button = event->AsButtonEvent();
				if (!button || !button->IsDown()) {
					continue;
				}
				const int code = Keys::Code(button);
				if (code == 0x01) {  // Esc
					capturing = nullptr;
					return true;
				}
				if (code == Keys::kNone || Keys::IsGamepad(code) != captureGamepad) {
					continue;
				}
				*capturing = code;
				capturing = nullptr;
				dirty = true;
				saveNow = true;  // written with the next frame
				return true;
			}
			return false;
		}

		void __stdcall OnMenuEvent(SKSEMenuFramework::Model::EventType a_type)
		{
			switch (a_type) {
			case SKSEMenuFramework::Model::EventType::kBeforeRender:
				if (renamePending) {
					renamePending = false;
					ApplyNames();
				}
				SaveIfDue(false);
				break;
			case SKSEMenuFramework::Model::EventType::kCloseMenu:
				capturing = nullptr;
				SaveIfDue(true);
				break;
			default:
				break;
			}
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			logs::info("SKSE Menu Framework not installed: settings only in the INI");
			return;
		}
		sectionName = T("Item Inspection");
		settingsName = T("Settings");
		languagesName = T("Languages");
		SKSEMenuFramework::SetSection(sectionName);
		SKSEMenuFramework::AddSectionItem(settingsName, RenderSettings);
		SKSEMenuFramework::AddSectionItem(languagesName, RenderLanguages);
		SKSEMenuFramework::AddInputEvent(OnInput);
		SKSEMenuFramework::AddEvent(OnMenuEvent, 0.0f);
		logs::info("Settings page added to SKSE Menu Framework");
	}
}
