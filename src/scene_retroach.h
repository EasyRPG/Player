#ifndef EP_SCENE_RETROACH_H
#define EP_SCENE_RETROACH_H

#include <cstddef>
#include <memory>
#include <string>

#include "scene.h"

class Window_Base;
class Window_Command;
class Window_Keyboard;

class Scene_RetroAch : public Scene {
public:
	Scene_RetroAch();
	void Start() override;

protected:
	void vUpdate() override;

private:
	enum class Mode {
		Main,
		UsernameInput,
		PasswordInput
	};

	void RefreshInfoWindow();
	void RefreshAccountCommands();

	void BeginCredentialInput(Mode field);
	void UpdateCredentialInput();
	void FinishCredentialInput();
	void RefreshCredentialWindow();
	void RefreshKeyboardPage();

	void BeginLogin();
	void UpdateLoginState();

	std::string MaskPassword() const;

	Mode mode = Mode::Main;

	std::unique_ptr<Window_Command> command_window;
	std::unique_ptr<Window_Base> info_window;

	std::unique_ptr<Window_Base> input_window;
	std::unique_ptr<Window_Keyboard> keyboard_window;

	std::string username;
	std::string password;
	std::string status_text;

	bool waiting_for_login = false;
	std::size_t keyboard_page = 0;
};

#endif
