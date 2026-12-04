#include "HUD.h"
#include "Inspect.h"
#include "Lang.h"
#include "Menu.h"
#include "QuickLoot.h"
#include "Seen.h"
#include "Settings.h"
#include "SmoothCam.h"

namespace
{
	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kPostLoad:
			SmoothCam::Listen();
			QuickLoot::Connect();
			break;
		case SKSE::MessagingInterface::kPostPostLoad:
			SmoothCam::Request();
			break;
		case SKSE::MessagingInterface::kInputLoaded:
			Inspect::RegisterInput();
			break;
		case SKSE::MessagingInterface::kDataLoaded:
			Inspect::InstallPickUpHook();
			Settings::Load();
			Lang::Set(Settings::Get().language);
			Menu::Register();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			Inspect::Reset();
			break;
		case SKSE::MessagingInterface::kNewGame:
			Inspect::Reset();
			SKSE::GetTaskInterface()->AddTask(Inspect::InstallLateCameraHook);  // after SmoothCam hooked the camera
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
			SKSE::GetTaskInterface()->AddTask(Inspect::InstallLateCameraHook);
			break;
		default:
			break;
		}
	}
}

SKSE_PLUGIN_LOAD(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse, { .trampoline = true, .trampolineSize = 256 });  // inventory zoom calls, player skeleton update call, container lid
	logs::info("Item Inspection loading");

	Seen::Register();
	Inspect::InstallHooks();
	HUD::InstallCrosshairHook();
	SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
	return true;
}
