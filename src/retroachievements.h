#ifndef EP_RETROACHIEVEMENTS_H
#define EP_RETROACHIEVEMENTS_H

#include <cstdint>
#include <string>

namespace RetroAchievements {

	bool Initialize();
	void SetNativeWindowHandle(
		void* native_window_handle
	);
	bool IsRAIntegrationLoaded();
	bool HandleRAIntegrationMenuCommand(
		std::uint32_t menu_item_id
	);
	void Shutdown();
	void DoFrame();
	bool IsInitialized();
	bool BeginLoginWithSavedToken();
	bool HasSavedLogin();
	void ClearSavedLogin();
	void BeginLogin(const std::string& username, const std::string& password);
	void Logout();

	bool IsLoginPending();
	bool IsLoggedIn();

	const std::string& GetUsername();
	const std::string& GetDisplayName();
	const std::string& GetToken();
	const std::string& GetLastError();
	std::uint32_t GetScore();

} // namespace RetroAchievements
#endif
