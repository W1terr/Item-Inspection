#include "Settings.h"

#include <Windows.h>

#include <filesystem>

namespace Settings
{
	namespace
	{
		Values values;

		// Data\SKSE\Plugins as the game sees it: from the game's own folder (the working folder isn't always the game
		// folder, and under Mod Organizer our DLL's path is its real mod folder: a file written there would bypass the
		// virtual Data folder and its overwrite). Absolute, since GetPrivateProfileString looks for relative paths in the
		// Windows folder.
		const std::filesystem::path& PluginsFolder()
		{
			static const std::filesystem::path path = [] {
				wchar_t buffer[MAX_PATH]{};
				const auto game = GetModuleFileNameW(nullptr, buffer, MAX_PATH) > 0 ? std::filesystem::path(buffer).parent_path() :
				                                                                       std::filesystem::current_path();
				return game / "Data" / "SKSE" / "Plugins";
			}();
			return path;
		}

		// the mod's own INI: the defaults
		std::filesystem::path PluginIni() { return PluginsFolder() / "ItemInspection.ini"; }

		// The player's own settings, as the menu leaves them, read on top of the mod's INI. A file the mod doesn't ship, so
		// Mod Organizer puts it in overwrite (Vortex leaves it alone) and a mod update or reinstall (a fresh INI with the
		// defaults) doesn't reset it.
		std::filesystem::path UserIni() { return PluginsFolder() / "ItemInspection_User.ini"; }

		// where 2.5 - 3.1 kept them (Documents\My Games\Skyrim Special Edition\SKSE): taken over once, then not read again
		std::filesystem::path OldUserIni()
		{
			const auto folder = SKSE::log::log_directory();
			return folder ? *folder / "ItemInspection.ini" : std::filesystem::path{};
		}

		std::filesystem::path current;  // the INI being read / written
		bool                  userFile{ false };  // current is the player's own settings file

		// chosen in the installer (FOMOD), always read from the plugin's INI: a reinstall with another choice must win
		bool InstallerKey(std::string_view a_key) { return a_key == "bStowOverShoulder"; }
		bool                  writeFailed{ false };
		DWORD                 writeError{ 0 };

		std::wstring Wide(std::string_view a_text) { return { a_text.begin(), a_text.end() }; }

		std::wstring ReadString(std::string_view a_section, std::string_view a_key)
		{
			wchar_t buffer[64]{};
			GetPrivateProfileStringW(Wide(a_section).c_str(), Wide(a_key).c_str(), L"", buffer, static_cast<DWORD>(std::size(buffer)), current.c_str());
			return buffer;
		}

		void WriteString(std::string_view a_section, std::string_view a_key, const std::string& a_value)
		{
			if (writeFailed) {
				return;
			}
			if (!WritePrivateProfileStringW(Wide(a_section).c_str(), Wide(a_key).c_str(), Wide(a_value).c_str(), current.c_str())) {
				writeFailed = true;
				writeError = GetLastError();
			}
		}

		// one table for reading and writing every setting
		template <class F>
		void ForEach(Values& a_values, F&& a_func)
		{
			a_func("General", "bEnabled", a_values.enabled);
			a_func("General", "bAlwaysInspect", a_values.alwaysInspect);
			a_func("General", "bInventoryInspect", a_values.inventoryInspect);
			a_func("General", "bInspectStolen", a_values.inspectStolen);
			a_func("General", "bTelekinesis", a_values.telekinesis);
			a_func("General", "bTelekinesisLight", a_values.telekinesisLight);
			a_func("General", "bTelekinesisSound", a_values.telekinesisSound);
			a_func("General", "bItemSound", a_values.itemSound);
			a_func("General", "fTelekinesisSize", a_values.telekinesisSize, kEffectSize);
			a_func("General", "bSkipGold", a_values.skipGold);
			a_func("General", "bSkipAmmo", a_values.skipAmmo);
			a_func("General", "bSkipKeys", a_values.skipKeys);
			a_func("General", "bSkipWeapons", a_values.skipWeapons);
			a_func("General", "bSkipArmor", a_values.skipArmor);
			a_func("General", "bSkipHarvest", a_values.skipHarvest);
			a_func("General", "bFirstPersonOnly", a_values.firstPersonOnly);
			a_func("General", "bBuyStoreItems", a_values.buyStoreItems);
			a_func("General", "bShowHint", a_values.showHint);
			a_func("General", "fHintX", a_values.hintX, kHintPosition);
			a_func("General", "fHintY", a_values.hintY, kHintPosition);
			a_func("General", "fHintSize", a_values.hintSize, kHintSize);
			a_func("General", "bShowItemInfo", a_values.showItemInfo);
			a_func("General", "iItemInfoSide", a_values.itemInfoSide);
			a_func("General", "fItemInfoY", a_values.itemInfoY, kHintPosition);
			a_func("General", "fItemInfoSize", a_values.itemInfoSize, kItemInfoSize);
			a_func("General", "bUniqueOnly", a_values.uniqueOnly);
			a_func("General", "bWorldWaits", a_values.worldWaits);
			a_func("General", "bFadeTransition", a_values.fadeTransition);
			a_func("General", "fFadeTime", a_values.fadeTime, kFadeTime);
			a_func("General", "iLanguage", a_values.language);

			a_func("Controls", "iStoreKey", a_values.storeKey);
			a_func("Controls", "iPutBackKey", a_values.putBackKey);
			a_func("Controls", "iStoreGamepadKey", a_values.storeGamepadKey);
			a_func("Controls", "iPutBackGamepadKey", a_values.putBackGamepadKey);
			a_func("Controls", "iLookKey", a_values.lookKey);
			a_func("Controls", "iLookGamepadKey", a_values.lookGamepadKey);
			a_func("Controls", "iSwitchViewKey", a_values.switchViewKey);
			a_func("Controls", "iSwitchViewGamepadKey", a_values.switchViewGamepadKey);
			a_func("Controls", "iEquipKey", a_values.equipKey);
			a_func("Controls", "iEquipGamepadKey", a_values.equipGamepadKey);
			a_func("Controls", "bHoldKeyToInspect", a_values.holdKeyToInspect);
			a_func("Controls", "iInspectKey", a_values.inspectKey);
			a_func("Controls", "iInspectGamepadKey", a_values.inspectGamepadKey);
			a_func("Controls", "bInvertLookY", a_values.invertLookY);
			a_func("Controls", "fMouseSensitivity", a_values.mouseSensitivity, kSensitivity);
			a_func("Controls", "fGamepadSensitivity", a_values.gamepadSensitivity, kSensitivity);
			a_func("Controls", "bInvertY", a_values.invertY);

			a_func("Hold", "fHoldRight", a_values.holdRight, kHoldRight);
			a_func("Hold", "fHoldForward", a_values.holdForward, kHoldForward);
			a_func("Hold", "fHoldUp", a_values.holdUp, kHoldUp);
			a_func("Hold", "fHoldHeight", a_values.holdHeight, kHoldHeight);
			a_func("Hold", "fItemRight", a_values.itemRight, kItemOffset);
			a_func("Hold", "fItemForward", a_values.itemForward, kItemOffset);
			a_func("Hold", "fItemUp", a_values.itemUp, kItemOffset);
			a_func("Hold", "fHandTurn", a_values.handTurn, kHandAngle);
			a_func("Hold", "fHandTilt", a_values.handTilt, kHandAngle);
			a_func("Hold", "fHandRoll", a_values.handRoll, kHandAngle);
			a_func("Hold", "fItemSize", a_values.itemScale, kItemScale);
			a_func("Weapons", "fWeaponRight", a_values.weaponRight, kHoldRight);
			a_func("Weapons", "fWeaponForward", a_values.weaponForward, kHoldForward);
			a_func("Weapons", "fWeaponUp", a_values.weaponUp, kHoldUp);
			a_func("Weapons", "fWeaponLeanLeft", a_values.weaponLeanLeft, kHandAngle);
			a_func("Weapons", "fWeaponLeanForward", a_values.weaponLeanForward, kHandAngle);
			a_func("Weapons", "fWeaponRoll", a_values.weaponRoll, kHandAngle);
			a_func("Weapons", "bEquipWeapons", a_values.equipWeapons);
			a_func("Weapons", "fGripSlide", a_values.gripSlide, kGripSlide);
			a_func("Weapons", "fTwoHandedGripSlide", a_values.twoHandedGripSlide, kGripSlide);
			a_func("Weapons", "fGripTurn", a_values.gripTurn, kHandAngle);
			a_func("Weapons", "fGripTilt", a_values.gripTilt, kGripAngle);
			a_func("Bows", "fBowRight", a_values.bowRight, kHoldRight);
			a_func("Bows", "fBowForward", a_values.bowForward, kHoldForward);
			a_func("Bows", "fBowUp", a_values.bowUp, kHoldUp);
			a_func("Bows", "fBowLeanLeft", a_values.bowLeanLeft, kHandAngle);
			a_func("Bows", "fBowLeanForward", a_values.bowLeanForward, kHandAngle);
			a_func("ThirdPerson", "bThirdPerson", a_values.thirdPerson);
			a_func("ThirdPerson", "fCameraRight", a_values.cameraRight, kCameraSide);
			a_func("ThirdPerson", "fCameraBack", a_values.cameraBack, kCameraBack);
			a_func("ThirdPerson", "fCameraUp", a_values.cameraUp, kCameraUp);
			a_func("ThirdPerson", "fCameraTime", a_values.cameraTime, kTime);
			a_func("ThirdPerson", "fAnimationWait", a_values.animationWait, kWait);
			a_func("ThirdPerson", "bStandStill", a_values.standStill);
			a_func("ThirdPerson", "bHeadLook", a_values.headLook);
			a_func("ThirdPerson", "bStowOverShoulder", a_values.stowOverShoulder);
			a_func("ThirdPerson", "fItemSize", a_values.bodyItemScale, kItemScale);
			a_func("ThirdPerson", "fItemRight", a_values.bodyItemRight, kItemOffset);
			a_func("ThirdPerson", "fItemForward", a_values.bodyItemForward, kItemOffset);
			a_func("ThirdPerson", "fItemUp", a_values.bodyItemUp, kItemOffset);
			a_func("ThirdPerson", "fHandRight", a_values.bodyHoldRight, kHoldRight);
			a_func("ThirdPerson", "fHandForward", a_values.bodyHoldForward, kHoldForward);
			a_func("ThirdPerson", "fHandUp", a_values.bodyHoldUp, kBodyHoldUp);
			a_func("ThirdPerson", "fWeaponGripSlide", a_values.bodyGripSlide, kGripSlide);
			a_func("ThirdPerson", "fTwoHandedGripSlide", a_values.bodyTwoHandedGripSlide, kGripSlide);
			a_func("ThirdPerson", "fWeaponGripTurn", a_values.bodyGripTurn, kHandAngle);
			a_func("ThirdPerson", "fWeaponGripTilt", a_values.bodyGripTilt, kGripAngle);
			a_func("QuickLoot", "bQuickLoot", a_values.quickLoot);
			a_func("QuickLoot", "fSearchTime", a_values.searchTime, kSearchTime);
			a_func("QuickLoot", "fSearchAgainTime", a_values.searchAgainTime, kSearchTime);
			a_func("QuickLoot", "bLootBodies", a_values.lootBodies);
			a_func("QuickLoot", "bBigChestsOnly", a_values.bigChestsOnly);
		}

		struct Reader
		{
			void operator()(std::string_view a_section, std::string_view a_key, bool& a_value) const
			{
				if (userFile && InstallerKey(a_key)) {
					return;
				}
				if (const auto text = ReadString(a_section, a_key); !text.empty()) {
					a_value = text != L"0" && text != L"false";
				}
			}
			void operator()(std::string_view a_section, std::string_view a_key, int& a_value) const
			{
				if (const auto text = ReadString(a_section, a_key); !text.empty()) {
					a_value = std::wcstol(text.c_str(), nullptr, 10);
				}
			}
			void operator()(std::string_view a_section, std::string_view a_key, float& a_value, Range a_range) const
			{
				if (const auto text = ReadString(a_section, a_key); !text.empty()) {
					a_value = std::clamp(std::wcstof(text.c_str(), nullptr), a_range.min, a_range.max);
				}
			}
		};

		struct Writer
		{
			void operator()(std::string_view a_section, std::string_view a_key, bool& a_value) const
			{
				if (userFile && InstallerKey(a_key)) {
					return;
				}
				WriteString(a_section, a_key, a_value ? "1" : "0");
			}
			void operator()(std::string_view a_section, std::string_view a_key, int& a_value) const
			{
				WriteString(a_section, a_key, std::to_string(a_value));
			}
			void operator()(std::string_view a_section, std::string_view a_key, float& a_value, Range) const
			{
				WriteString(a_section, a_key, std::format("{:.2f}", a_value));
			}
		};
	}

	const Values& Get()
	{
		return values;
	}

	Values& Edit()
	{
		return values;
	}

	// writes every setting to one file; false if Windows refused
	bool WriteAll(const std::filesystem::path& a_path, bool a_userFile)
	{
		current = a_path;
		userFile = a_userFile;
		writeFailed = false;
		ForEach(values, Writer{});
		userFile = false;
		if (writeFailed) {
			logs::warn("Couldn't write {} (Windows error {})", a_path.string(), writeError);
		}
		return !writeFailed;
	}

	std::filesystem::path PluginFolder()
	{
		return PluginsFolder();
	}

	void Load()
	{
		std::error_code error;
		current = PluginIni();
		userFile = false;
		logs::info("Settings file {}{}", current.string(), std::filesystem::exists(current, error) ? "" : " (not found: defaults)");
		ForEach(values, Reader{});
		const auto read = [](const std::filesystem::path& a_path) {
			current = a_path;
			userFile = true;
			ForEach(values, Reader{});
			userFile = false;
		};
		const auto user = UserIni();
		if (std::filesystem::exists(user, error)) {
			read(user);
			logs::info("Your settings read from {}", user.string());
		} else {
			// first start with this version: the settings so far (the mod's INI, and what 2.5 - 3.1 saved in Documents)
			// become the player's own file
			if (const auto old = OldUserIni(); !old.empty() && std::filesystem::exists(old, error)) {
				read(old);
				logs::info("Settings taken over from {} (not read from there any more)", old.string());
			}
			if (WriteAll(user, true)) {
				logs::info("Your settings are kept in {} from now on (mod updates don't reset them)", user.string());
			}
		}
		logs::info("Settings: enabled {}, always {}, inventory {}, keys store {} / {} put back {} / {}, hold ({}, {}, {}), item size {}",
			values.enabled, values.alwaysInspect, values.inventoryInspect, values.storeKey, values.storeGamepadKey, values.putBackKey,
			values.putBackGamepadKey, values.holdRight, values.holdForward, values.holdUp, values.itemScale);
	}

	bool Save()
	{
		const auto user = UserIni();
		if (WriteAll(user, true)) {
			logs::info("Settings saved to {}", user.string());
			return true;
		}
		logs::error("Settings not saved: {} couldn't be written", user.string());
		return false;
	}
}
