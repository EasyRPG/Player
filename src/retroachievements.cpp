#include "retroachievements.h"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include "achievement_popup.h"
#include "output.h"
#include "player.h"
#include "retroachievements_game.h"
#include "retroachievements_memory.h"
#include "utils.h"
#include "version.h"

extern "C" {
#include <rc_client.h>
#ifdef RC_CLIENT_SUPPORTS_RAINTEGRATION
#include <rc_client_raintegration.h>
#endif
}

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif
#endif

// ≪ Section Index ≫
// Client & Account State
// RAIntegration Developer Tools
// Saved Credentials
// Account Login Callback
// Official Achievement Events
// Client Callbacks
// HTTP Transport
// Client Lifecycle
// Account Session
// RAIntegration Window & Menu
// Official Game Support

namespace RetroAchievements {
	namespace {
		// ≪ Client & Account State ≫

		rc_client_t* client = nullptr;
		bool login_pending = false;

		std::string username;
		std::string display_name;
		std::string token;
		std::string last_error;
		std::uint32_t score = 0;

		// ≪ RAIntegration Developer Tools ≫
		// Local RAIntegration tools use a temporary EVMM memory bank

#ifdef RC_CLIENT_SUPPORTS_RAINTEGRATION
		std::wstring GetExecutableDirectory() {
			wchar_t path[MAX_PATH] = {};

			const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);

			if (length == 0 || length >= MAX_PATH) {
				return {};
			}

			std::wstring directory(path, length);

			const std::size_t separator = directory.find_last_of(L"\\/");

			if (separator == std::wstring::npos) {
				return {};
			}

			directory.resize(separator);

			return directory;
		}

		using RAReadMemoryByteFunc = unsigned char(__cdecl*)(unsigned int address);

		using RAReadMemoryBlockFunc = unsigned int(__cdecl*)(
		    unsigned int address, unsigned char* buffer, unsigned int num_bytes);

		using RAClearMemoryBanksFunc = void(__cdecl*)();

		using RAInstallMemoryBankFunc = void(__cdecl*)(
		    int bank_id, RAReadMemoryByteFunc reader, void* writer, int bank_size);

		using RAInstallMemoryBankBlockReaderFunc = void(__cdecl*)(int bank_id, RAReadMemoryBlockFunc reader);

		unsigned char __cdecl RAIntegrationReadEVMMByte(unsigned int address) {
			std::uint8_t value = 0;

			const std::uint32_t bytes_read = RetroAchievementsMemory::Read(address, &value, 1);

			if (bytes_read != 1) {
				return 0;
			}

			return value;
		}

		unsigned int __cdecl RAIntegrationReadEVMMBlock(
		    unsigned int address, unsigned char* buffer, unsigned int num_bytes) {
			if (!buffer || num_bytes == 0) {
				return 0;
			}

			for (unsigned int i = 0; i < num_bytes; ++i) {
				std::uint8_t value = 0;

				// Unmapped EVMM addresses read as zero in RAIntegration

				RetroAchievementsMemory::Read(address + i, &value, 1);

				buffer[i] = value;
			}

			return num_bytes;
		}

		bool InstallRAIntegrationEVMMDevelopmentWindow() {
			HMODULE module = GetModuleHandleW(L"RA_Integration-x64.dll");

			if (!module) {
				module = GetModuleHandleW(L"RA_Integration.dll");
			}

			if (!module) {
				Output::Warning("Could not find loaded RAIntegration DLL "
				                "while installing EVMM memory window.");

				return false;
			}

			const auto clear_memory_banks =
			    reinterpret_cast<RAClearMemoryBanksFunc>(GetProcAddress(module, "_RA_ClearMemoryBanks"));

			const auto install_memory_bank =
			    reinterpret_cast<RAInstallMemoryBankFunc>(GetProcAddress(module, "_RA_InstallMemoryBank"));

			const auto install_block_reader = reinterpret_cast<RAInstallMemoryBankBlockReaderFunc>(
			    GetProcAddress(module, "_RA_InstallMemoryBankBlockReader"));

			if (!clear_memory_banks || !install_memory_bank || !install_block_reader) {
				Output::Warning("RAIntegration memory-bank exports "
				                "could not be resolved.");

				return false;
			}
			// Development bank = 0x00000000–0x007FFFFF | actor skills start at 0x00800000

			constexpr int EVMM_DEVELOPMENT_SIZE = 0x00800000;

			clear_memory_banks();

			install_memory_bank(0, RAIntegrationReadEVMMByte, nullptr, EVMM_DEVELOPMENT_SIZE);

			install_block_reader(0, RAIntegrationReadEVMMBlock);

			Output::Debug("RAIntegration EVMM development window installed: "
			              "0x00000000 - 0x007FFFFF.");

			return true;
		}

		HWND raintegration_hwnd = nullptr;
		bool raintegration_loading = false;
		bool raintegration_loaded = false;

		void AttachRAIntegrationMenu(rc_client_t* ra_client, HWND hwnd) {
			if (!ra_client || !hwnd) {
				return;
			}

			HMENU menu_bar = GetMenu(hwnd);
			// Create a native menu bar when the window has none

			if (!menu_bar) {
				menu_bar = CreateMenu();

				if (!menu_bar) {
					Output::Warning("Could not create RAIntegration menu bar.");

					return;
				}

				if (!SetMenu(hwnd, menu_bar)) {
					Output::Warning("Could not attach RAIntegration menu bar.");

					DestroyMenu(menu_bar);

					return;
				}
			}

			rc_client_raintegration_rebuild_submenu(ra_client, menu_bar);

			Output::Debug("RAIntegration menu attached to EasyRPG window.");
		}

		void RC_CCONV RAIntegrationEventHandler(
		    const rc_client_raintegration_event_t* event, rc_client_t* ra_client) {
			if (!event || !ra_client) {
				return;
			}

			switch (event->type) {
			case RC_CLIENT_RAINTEGRATION_EVENT_MENUITEM_CHECKED_CHANGED:

				if (event->menu_item) {
					rc_client_raintegration_update_menu_item(ra_client, event->menu_item);
				}

				break;

			case RC_CLIENT_RAINTEGRATION_EVENT_MENU_CHANGED:

				if (raintegration_hwnd) {
					AttachRAIntegrationMenu(ra_client, raintegration_hwnd);
				}

				break;

			case RC_CLIENT_RAINTEGRATION_EVENT_HARDCORE_CHANGED:

				Output::Debug("RAIntegration Hardcore state changed.");

				break;

			case RC_CLIENT_RAINTEGRATION_EVENT_PAUSE:

				Output::Debug("RAIntegration requested emulator pause.");

				Player::Pause();

				break;

			default:
				break;
			}
		}

		void RC_CCONV RAIntegrationLoadCallback(
		    int result, const char* error_message, rc_client_t* ra_client, void*) {
			raintegration_loading = false;

			if (result != RC_OK) {
				raintegration_loaded = false;

				Output::Warning("RAIntegration load failed: {}", error_message ? error_message : "Unknown error");

				return;
			}

			raintegration_loaded = true;

			rc_client_raintegration_set_event_handler(ra_client, RAIntegrationEventHandler);

			InstallRAIntegrationEVMMDevelopmentWindow();
			const rc_client_raintegration_menu_t* menu = rc_client_raintegration_get_menu(ra_client);

			if (!menu) {
				Output::Warning("RAIntegration loaded, but no menu was returned.");
			} else {
				Output::Debug("RAIntegration menu contains {} items.", menu->num_items);

				for (std::uint32_t i = 0; i < menu->num_items; ++i) {
					const rc_client_raintegration_menu_item_t& item = menu->items[i];

					if (item.id == 0) {
						Output::Debug("RAIntegration Menu | Separator");

						continue;
					}

					Output::Debug("RAIntegration Menu | ID={} | {} | Enabled={} | Checked={}", item.id,
					    item.label ? item.label : "", item.enabled, item.checked);
				}
			}

			if (raintegration_hwnd) {
				AttachRAIntegrationMenu(ra_client, raintegration_hwnd);
			}

			Output::Debug("RAIntegration loaded through rc_client.");
		}
#endif

		// ≪ Saved Credentials ≫

		struct SavedCredentials {
			std::string username;
			std::string token;
		};
		std::filesystem::path GetCredentialsPath() {
#ifdef _WIN32

			const DWORD required = GetEnvironmentVariableA("LOCALAPPDATA", nullptr, 0);

			if (required == 0) {
				return {};
			}

			std::string local_app_data(static_cast<std::size_t>(required), '\0');

			const DWORD written = GetEnvironmentVariableA("LOCALAPPDATA", local_app_data.data(), required);

			if (written == 0 || written >= required) {
				return {};
			}

			local_app_data.resize(static_cast<std::size_t>(written));

			return std::filesystem::path(local_app_data) / "EasyRPG" / "retroachievements.credentials";
#else
			return {};
#endif
		}

		bool SaveCredentials(const std::string& saved_username, const std::string& saved_token) {
			if (saved_username.empty() || saved_token.empty()) {
				return false;
			}

			const std::filesystem::path path = GetCredentialsPath();

			if (path.empty()) {
				return false;
			}

			std::error_code error;

			std::filesystem::create_directories(path.parent_path(), error);

			if (error) {
				Output::Warning("Could not create RetroAchievements credentials directory.");

				return false;
			}

			std::ofstream file(path, std::ios::out | std::ios::trunc);

			if (!file) {
				Output::Warning("Could not save RetroAchievements credentials.");

				return false;
			}

			file << saved_username << '\n' << saved_token << '\n';

			Output::Debug("RetroAchievements login credentials saved.");

			return true;
		}
		SavedCredentials LoadCredentials() {
			SavedCredentials credentials;

			const std::filesystem::path path = GetCredentialsPath();

			if (path.empty()) {
				return credentials;
			}

			std::ifstream file(path);

			if (!file) {
				return credentials;
			}

			std::getline(file, credentials.username);

			std::getline(file, credentials.token);

			return credentials;
		}
		void DeleteCredentialsFile() {
			const std::filesystem::path path = GetCredentialsPath();

			if (path.empty()) {
				return;
			}

			std::error_code error;

			std::filesystem::remove(path, error);
		}

		// ≪ Account Login Callback ≫

		void RC_CCONV LoginCallback(int result, const char* error_message, rc_client_t* ra_client, void*) {
			login_pending = false;

			if (result != RC_OK) {
				last_error = error_message ? error_message : "Login failed.";
				Output::Warning("RetroAchievements login failed: {}", last_error);
				return;
			}

			const rc_client_user_t* user = rc_client_get_user_info(ra_client);
			if (!user) {
				last_error = "Login succeeded but no user data was returned.";
				return;
			}

			username = user->username ? user->username : "";
			display_name = user->display_name ? user->display_name : username;
			token = user->token ? user->token : "";
			score = user->score;
			last_error.clear();
			if (!username.empty() && !token.empty()) {
				SaveCredentials(username, token);
			}
			Output::Debug("RetroAchievements login successful: {}", display_name);
		}

		// ≪ Official Achievement Events ≫
		// Popup data from an achievement in the RA catalog | local TSV popups use AchievementManager

		void ShowOfficialAchievementPopup(const rc_client_achievement_t& achievement) {
			Output::Debug("RA Achievement Unlocked: {} | ID={} | {}",
			    achievement.title ? achievement.title : "Unknown", achievement.id,
			    achievement.description ? achievement.description : "");

			AchievementPopup::PopupData popup;
			popup.achievement_id = achievement.id;
			popup.title = achievement.title ? achievement.title : "";
			popup.description = achievement.description ? achievement.description : "";
			popup.badge_name = achievement.badge_name ? achievement.badge_name : "";
			popup.official = true;

			AchievementPopup::Show(popup);
		}

		// ≪ Client Callbacks ≫

		uint32_t RC_CCONV ReadMemory(uint32_t address, uint8_t* buffer, uint32_t num_bytes, rc_client_t*) {
			return RetroAchievementsMemory::Read(address, buffer, num_bytes);
		}

		void RC_CCONV LogMessage(const char* message, const rc_client_t*) {
			if (message) {
				Output::Debug("RA: {}", message);
			}
		}

		void RC_CCONV EventHandler(const rc_client_event_t* event, rc_client_t*) {
			if (!event) {
				return;
			}
			switch (event->type) {
			case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
				if (event->achievement) {
					ShowOfficialAchievementPopup(*event->achievement);
				}
				break;

			case RC_CLIENT_EVENT_GAME_COMPLETED:
				Output::Debug("RA Game Completed.");
				break;
			case RC_CLIENT_EVENT_SERVER_ERROR:
				if (event->server_error) {
					Output::Warning("RA Server Error: {}",
					    event->server_error->error_message ? event->server_error->error_message : "Unknown error");
				}
				break;
			case RC_CLIENT_EVENT_DISCONNECTED:
				Output::Warning("RetroAchievements disconnected.");
				break;
			case RC_CLIENT_EVENT_RECONNECTED:
				Output::Debug("RetroAchievements reconnected.");
				break;
			default:
				break;
			}
		}

		// ≪ HTTP Transport ≫

#ifdef _WIN32
		struct HttpResult {
			int status_code = 0;
			std::string body;
			std::string error;
		};

		HttpResult PerformHttpRequest(const rc_api_request_t* request, rc_client_t* ra_client) {
			HttpResult result;

			if (!request || !request->url || request->url[0] == '\0') {
				result.error = "Invalid RetroAchievements request.";
				return result;
			}

			std::string user_agent = "EasyRPG-Player/0.1 (Windows)";
			char clause[128] = {};
			if (rc_client_get_user_agent_clause(ra_client, clause, sizeof(clause)) > 0) {
				user_agent += " ";
				user_agent += clause;
			}

			const std::wstring wide_url = Utils::ToWideString(request->url);
			URL_COMPONENTS parts{};
			parts.dwStructSize = sizeof(parts);
			parts.dwSchemeLength = static_cast<DWORD>(-1);
			parts.dwHostNameLength = static_cast<DWORD>(-1);
			parts.dwUrlPathLength = static_cast<DWORD>(-1);
			parts.dwExtraInfoLength = static_cast<DWORD>(-1);

			if (!WinHttpCrackUrl(wide_url.c_str(), 0, 0, &parts)) {
				result.error = "Could not parse RetroAchievements URL.";
				return result;
			}

			const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
			std::wstring path = L"/";
			if (parts.lpszUrlPath && parts.dwUrlPathLength > 0) {
				path.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
			}
			if (parts.lpszExtraInfo && parts.dwExtraInfoLength > 0) {
				path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
			}

			const bool secure = (parts.nScheme == INTERNET_SCHEME_HTTPS);
			const std::wstring wide_user_agent = Utils::ToWideString(user_agent);

			HINTERNET session = WinHttpOpen(wide_user_agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
			    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
			if (!session) {
				result.error = "Could not initialize WinHTTP.";
				return result;
			}

			WinHttpSetTimeouts(session, 10000, 10000, 10000, 10000);

			HINTERNET connection = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
			if (!connection) {
				result.error = "Could not connect to RetroAchievements.";
				WinHttpCloseHandle(session);
				return result;
			}

			const bool is_post = request->post_data != nullptr;
			HINTERNET http_request = WinHttpOpenRequest(connection, is_post ? L"POST" : L"GET", path.c_str(),
			    nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
			if (!http_request) {
				result.error = "Could not create RetroAchievements request.";
				WinHttpCloseHandle(connection);
				WinHttpCloseHandle(session);
				return result;
			}

			std::wstring headers;
			const void* body = WINHTTP_NO_REQUEST_DATA;
			DWORD body_size = 0;

			if (is_post) {
				const char* content_type =
				    request->content_type ? request->content_type : "application/x-www-form-urlencoded";
				headers = L"Content-Type: " + Utils::ToWideString(content_type) + L"\r\n";
				body = request->post_data;
				body_size = static_cast<DWORD>(std::strlen(request->post_data));
			}

			const BOOL sent = WinHttpSendRequest(http_request,
			    headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
			    headers.empty() ? 0 : static_cast<DWORD>(-1L), const_cast<void*>(body), body_size, body_size, 0);

			if (!sent || !WinHttpReceiveResponse(http_request, nullptr)) {
				result.error = "Could not receive a response from RetroAchievements.";
				WinHttpCloseHandle(http_request);
				WinHttpCloseHandle(connection);
				WinHttpCloseHandle(session);
				return result;
			}

			DWORD http_status = 0;
			DWORD status_size = sizeof(http_status);
			if (WinHttpQueryHeaders(http_request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
			        WINHTTP_HEADER_NAME_BY_INDEX, &http_status, &status_size, WINHTTP_NO_HEADER_INDEX)) {
				result.status_code = static_cast<int>(http_status);
			}

			while (true) {
				DWORD available = 0;
				if (!WinHttpQueryDataAvailable(http_request, &available)) {
					result.error = "Could not read RetroAchievements response.";
					break;
				}
				if (available == 0) {
					break;
				}

				std::string buffer(static_cast<std::size_t>(available), '\0');
				DWORD bytes_read = 0;
				if (!WinHttpReadData(http_request, buffer.data(), available, &bytes_read)) {
					result.error = "Could not read RetroAchievements response.";
					break;
				}
				result.body.append(buffer.data(), static_cast<std::size_t>(bytes_read));
			}

			WinHttpCloseHandle(http_request);
			WinHttpCloseHandle(connection);
			WinHttpCloseHandle(session);
			return result;
		}
#endif
		void RC_CCONV ServerCall(const rc_api_request_t* request, rc_client_server_callback_t callback,
		    void* callback_data, rc_client_t* ra_client) {
			if (!callback) {
				return;
			}

			rc_api_server_response_t response{};

#ifdef _WIN32
			const HttpResult result = PerformHttpRequest(request, ra_client);
			if (!result.error.empty()) {
				response.body = result.error.c_str();
				response.body_length = result.error.size();
				response.http_status_code = RC_API_SERVER_RESPONSE_CLIENT_ERROR;
			} else {
				response.body = result.body.c_str();
				response.body_length = result.body.size();
				response.http_status_code = result.status_code;
			}
			callback(&response, callback_data);
#else
			static const char error[] = "RetroAchievements networking is Windows-only for now.";
			response.body = error;
			response.body_length = sizeof(error) - 1;
			response.http_status_code = RC_API_SERVER_RESPONSE_CLIENT_ERROR;
			callback(&response, callback_data);
#endif
		}
	} // namespace

	// ≪ Client Lifecycle ≫

	void DoFrame() {
		if (!client) {
			return;
		}

#ifdef RC_CLIENT_SUPPORTS_RAINTEGRATION
		// RAIntegration tools refresh on every emulated frame

		if (raintegration_loaded) {
			rc_client_do_frame(client);

			return;
		}
#endif
		// Process frames on demand when RAIntegration is inactive

		if (!rc_client_is_processing_required(client)) {
			return;
		}

		rc_client_do_frame(client);
	}

	bool Initialize() {
		if (client != nullptr) {
			return true;
		}

		client = rc_client_create(ReadMemory, ServerCall);

		if (client == nullptr) {
			Output::Warning("Could not create RetroAchievements client.");

			return false;
		}

		rc_client_set_event_handler(client, EventHandler);

		rc_client_enable_logging(client, RC_CLIENT_LOG_LEVEL_VERBOSE, LogMessage);

		rc_client_set_hardcore_enabled(client, 0);

		Output::Debug("RetroAchievements rc_client initialized.");

		return true;
	}

	void Shutdown() {
		if (!client) {
			return;
		}

#ifdef RC_CLIENT_SUPPORTS_RAINTEGRATION
		if (raintegration_loaded) {
			rc_client_unload_raintegration(client);

			raintegration_loaded = false;
			raintegration_loading = false;
		}
#endif
		rc_client_destroy(client);
		client = nullptr;
		RetroAchievementsGame::Reset();
		login_pending = false;
		username.clear();
		display_name.clear();
		token.clear();
		last_error.clear();
		score = 0;
	}

	bool IsInitialized() { return client != nullptr; }

	// ≪ Account Session ≫

	void BeginLogin(const std::string& requested_username, const std::string& password) {
		last_error.clear();

		if (!Initialize()) {
			last_error = "RetroAchievements client is unavailable.";
			return;
		}
		if (requested_username.empty()) {
			last_error = "Username is empty.";
			return;
		}
		if (password.empty()) {
			last_error = "Password is empty.";
			return;
		}

		if (rc_client_get_user_info(client)) {
			rc_client_logout(client);
		}

		username.clear();
		display_name.clear();
		token.clear();
		score = 0;
		login_pending = true;

		rc_client_begin_login_with_password(
		    client, requested_username.c_str(), password.c_str(), LoginCallback, nullptr);
	}

	void Logout() {
		if (client) {
			rc_client_logout(client);
		}

		DeleteCredentialsFile();

		login_pending = false;

		username.clear();
		display_name.clear();
		token.clear();
		last_error.clear();

		score = 0;

		Output::Debug("RetroAchievements user logged out.");
	}

	bool BeginLoginWithSavedToken() {
		if (!Initialize()) {
			return false;
		}

		const SavedCredentials credentials = LoadCredentials();

		if (credentials.username.empty() || credentials.token.empty()) {
			return false;
		}

		if (IsLoggedIn()) {
			return true;
		}

		username.clear();
		display_name.clear();
		token.clear();
		score = 0;

		last_error.clear();

		login_pending = true;

		Output::Debug("Attempting RetroAchievements automatic login.");

		rc_client_begin_login_with_token(
		    client, credentials.username.c_str(), credentials.token.c_str(), LoginCallback, nullptr);

		return true;
	}

	bool HasSavedLogin() {
		const SavedCredentials credentials = LoadCredentials();

		return !credentials.username.empty() && !credentials.token.empty();
	}
	void ClearSavedLogin() {
		DeleteCredentialsFile();

		Output::Debug("RetroAchievements saved login removed.");
	}
	bool IsLoginPending() { return login_pending; }

	bool IsLoggedIn() { return client && rc_client_get_user_info(client) != nullptr; }

	const std::string& GetUsername() { return username; }
	const std::string& GetDisplayName() { return display_name; }
	const std::string& GetToken() { return token; }
	const std::string& GetLastError() { return last_error; }
	std::uint32_t GetScore() { return score; }

	// ≪ RAIntegration Window & Menu ≫

	void SetNativeWindowHandle(void* native_window_handle) {
#if defined(_WIN32) && defined(RC_CLIENT_SUPPORTS_RAINTEGRATION)
		if (!native_window_handle) {
			return;
		}

		const HWND hwnd = static_cast<HWND>(native_window_handle);

		raintegration_hwnd = hwnd;

		// Refresh the window handle and menu on an existing attachment

		if (raintegration_loaded) {
			rc_client_raintegration_update_main_window_handle(client, hwnd);

			AttachRAIntegrationMenu(client, hwnd);

			return;
		}

		if (raintegration_loading) {
			return;
		}

		if (!Initialize()) {
			return;
		}

		const std::wstring directory = GetExecutableDirectory();

		if (directory.empty()) {
			Output::Warning("Could not determine executable directory "
			                "for RAIntegration.");

			return;
		}

		const std::string version = Version::GetVersionString(false, false);

		raintegration_loading = true;

		Output::Debug("Loading RAIntegration through rc_client...");

		rc_client_begin_load_raintegration(
		    client, directory.c_str(), hwnd, "EasyRPG Player", version.c_str(), RAIntegrationLoadCallback, nullptr);
#else
		(void)native_window_handle;
#endif
	}

	bool IsRAIntegrationLoaded() {
#ifdef RC_CLIENT_SUPPORTS_RAINTEGRATION
		return raintegration_loaded;
#else
		return false;
#endif
	}

	bool HandleRAIntegrationMenuCommand(std::uint32_t menu_item_id) {
#ifdef RC_CLIENT_SUPPORTS_RAINTEGRATION
		if (!client || !raintegration_loaded || menu_item_id == 0) {
			return false;
		}

		const int handled = rc_client_raintegration_activate_menu_item(client, menu_item_id);

		if (handled) {
			Output::Debug("RAIntegration menu command activated: ID={}", menu_item_id);
		}

		return handled != 0;
#else
		(void)menu_item_id;

		return false;
#endif
	}

	// ≪ Official Game Support ≫
	// EasyRPG identification, need platform ID and canonical hash support

	bool BeginIdentifyGame(const std::string& game_path) {
		if (!Initialize()) {
			return false;
		}

		return RetroAchievementsGame::BeginIdentifyAndLoad(client, game_path);
	}

	// An existing RA hash can be looked up directly in the catalog

	bool BeginLoadGameFromHash(const std::string& hash) {
		if (!Initialize()) {
			return false;
		}

		return RetroAchievementsGame::BeginLoadFromHash(client, hash);
	}

	bool IsGameLoadPending() { return RetroAchievementsGame::IsLoadPending(); }

	bool IsGameLoaded() { return RetroAchievementsGame::IsLoaded(); }

	std::uint32_t GetGameId() { return RetroAchievementsGame::GetGameId(); }

	std::uint32_t GetGameConsoleId() { return RetroAchievementsGame::GetConsoleId(); }

	const std::string& GetGameTitle() { return RetroAchievementsGame::GetGameTitle(); }

	const std::string& GetGameHash() { return RetroAchievementsGame::GetGameHash(); }

	const std::string& GetGameLoadError() { return RetroAchievementsGame::GetLastError(); }
} // namespace RetroAchievements
