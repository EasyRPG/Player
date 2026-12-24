#include "transition.h"
#include "audio.h"
#include "baseui.h"
#include "bitmap.h"
#include "drawable_mgr.h"
#include "graphics.h"
#include "player.h"
#include "scene.h"
#include "doctest.h"

TEST_SUITE_BEGIN("Transition");

namespace {

class TestUi : public BaseUi {
	public:
		TestUi() : BaseUi(Game_Config()) {
			main_surface = Bitmap::Create(Player::screen_width, Player::screen_height, Color(0, 0, 0, 255));
		}
		bool ProcessEvents() override { return true; }
		void UpdateDisplay() override {}
		AudioInterface& GetAudio() override { return audio; }
		void vGetConfig(Game_ConfigVideo&) const override {}
	private:
		EmptyAudio audio = EmptyAudio(Game_ConfigAudio());
};

class TestScene : public Scene {
	public:
		void DrawBackground(Bitmap& dst) override { dst.Fill(Color(200, 200, 200, 255)); }
};

class TestPicture : public Drawable {
	public:
		TestPicture(Bitmap::BlendMode mode) : Drawable(0), mode(mode) { DrawableMgr::Register(this); }
		void Draw(Bitmap& dst) override { dst.Blit(0, 0, *bitmap, bitmap->GetRect(), Opacity::Opaque(), mode); }
	private:
		Bitmap::BlendMode mode;
		BitmapRef bitmap = Bitmap::Create(Player::screen_width, Player::screen_height, Color(255, 128, 0, 255));
};

void TestOpaque() {
	auto& transition = Transition::instance();
	auto dst = DisplayUi->GetDisplaySurface();

	for (transition.Update(); transition.IsActive(); transition.Update()) {
		transition.Draw(*dst);
		CHECK_EQ(dst->ComputeImageOpacity(), ImageOpacity::Opaque);
	}
}

}

TEST_CASE("BlendModesStayOpaque") {
	Bitmap::SetFormat(format_R8G8B8A8_a().format());

	DisplayUi = std::make_shared<TestUi>();
	Scene::instance = std::make_shared<TestScene>();
	Graphics::UpdateSceneCallback();

	for (auto mode: { Bitmap::BlendMode::Normal, Bitmap::BlendMode::Multiply, Bitmap::BlendMode::Overlay }) {
		CAPTURE(static_cast<int>(mode));
		TestPicture picture(mode);

		Transition::instance().InitErase(Transition::TransitionMosaicOut, nullptr, 3);
		TestOpaque();

		Transition::instance().InitShow(Transition::TransitionMosaicIn, nullptr, 3);
		TestOpaque();
	}

	Scene::instance.reset();
	Graphics::UpdateSceneCallback();
	DisplayUi.reset();
}

TEST_SUITE_END();
