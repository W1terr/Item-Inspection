#pragma once

// SmoothCam moves the 3rd person camera itself. Normally our camera code runs after SmoothCam's every frame and only
// its crosshair is asked for (through its modder API). If SmoothCam's camera hook ended up after ours (fallback), the
// camera itself is asked for too while it flies in over the shoulder. Without SmoothCam all of this does nothing.
namespace SmoothCam
{
	void Listen();   // SKSE kPostLoad: wait for SmoothCam's interface
	void Request();  // SKSE kPostPostLoad: ask for it

	// its crosshair (hidden while holding); a_camera: also the camera (SmoothCam leaves it alone until GiveBack). Asking
	// again for what we have does nothing.
	void Take(bool a_camera);
	void GiveBack();
	bool HasCamera();   // we may move the camera: it's ours, or SmoothCam isn't there
	// Fallback only: where SmoothCam will put the camera for the player (while the camera is ours, the game's own camera
	// is somewhere else): the camera flies back there and SmoothCam goes on from there. None without SmoothCam or with it
	// switched off.
	std::optional<RE::NiPoint3> Goal();
}
