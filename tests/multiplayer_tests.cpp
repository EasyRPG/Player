#include "game_config.h"
#include "multiplayer/chat_filter.h"
#include "multiplayer/mp_sync_helpers.h"
#include "multiplayer/net_address.h"
#include "multiplayer/protocol.h"
#include "multiplayer/tcp_transport.h"
#include "multiplayer/whitelist.h"
#include <lcf/inireader.h>
#include <cassert>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

using namespace Multiplayer;

static std::vector<uint8_t> ReadBinaryFile(const std::string& path) {
	std::ifstream ifs(path, std::ios::binary);
	if (!ifs) return {};
	return std::vector<uint8_t>((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

static void TestNetAddress() {
	NetAddress a;
	std::string err;
	assert(ParseNetAddress("x.easyrpg.org", a, &err) && a.host == "x.easyrpg.org" && a.port == 6500 && !a.has_scheme && !a.has_explicit_port);
	assert(ParseNetAddress("127.0.0.1:7777", a, &err) && a.host == "127.0.0.1" && a.port == 7777 && a.has_explicit_port);
	assert(ParseNetAddress("[::1]:8080", a, &err) && a.host == "::1" && a.port == 8080 && a.is_ipv6_literal && a.has_explicit_port);
	assert(ParseNetAddress("ws://example.com/mp", a, &err) && a.has_scheme && !a.use_tls && a.port == 80 && !a.has_explicit_port && a.path == "/mp");
	assert(ParseNetAddress("ws://example.com:6500?token=1", a, &err) && a.port == 6500 && a.path == "?token=1");
	assert(ParseNetAddress("wss://example.com:9443/ws", a, &err) && a.has_scheme && a.use_tls && a.port == 9443 && a.has_explicit_port && a.path == "/ws");
	assert(ParseNetAddress("https://gm.example.com/gm", a, &err) && a.has_scheme && a.is_http_scheme && a.use_tls && a.port == 443);
	assert(IsHttpUrl("https://gm.example.com/gm") && !IsHttpUrl("javascript:alert(1)") && !IsHttpUrl("ws://example.com"));
	assert(FormatNetAddress(a) == "https://gm.example.com/gm");
	assert(EndpointsEqual("ws://example.com", "ws://example.com/"));
	assert(!ParseNetAddress("", a, &err));
	assert(!ParseNetAddress("a|b:6500", a, &err));
	assert(!ParseNetAddress("bad host:6500", a, &err));
	assert(!ParseNetAddress("ftp://example.com", a, &err));
	assert(!ParseNetAddress("[]", a, &err));
	assert(!ParseNetAddress("[::1", a, &err));
	assert(!ParseNetAddress("host:0", a, &err));
	assert(!ParseNetAddress("host:70000", a, &err));
	assert(!ParseNetAddress("::1", a, &err));

	assert(IsLoopbackHost("localhost"));
	assert(IsLoopbackHost("[::1]"));
	assert(IsLoopbackHost("::ffff:127.0.0.1"));
	assert(IsPrivateOrLocalHost("192.168.1.10"));
	assert(IsPrivateOrLocalHost("10.0.0.5"));
	assert(IsPrivateOrLocalHost("172.16.0.1"));
	assert(IsPrivateOrLocalHost("172.31.255.254"));
	assert(IsPrivateOrLocalHost("169.254.1.2"));
	assert(IsPrivateOrLocalHost("device.local"));
	assert(IsPrivateOrLocalHost("fd12::1"));
	assert(IsPrivateOrLocalHost("fe80::1"));
	assert(IsPrivateOrLocalHost("::ffff:192.168.1.1"));
	assert(!IsPrivateOrLocalHost("172.32.0.1"));
	assert(!IsPrivateOrLocalHost("192.0.2.1"));
	assert(!IsPrivateOrLocalHost("192.168.evil.com"));
	assert(!IsPrivateOrLocalHost("example.com"));
}

static void TestRelayAndSavedServers() {
	auto def_relays = ParseRelayServerList("");
	assert(def_relays.size() == 1 && def_relays[0] == "x.easyrpg.org");
	auto custom_relays = ParseRelayServerList("x.easyrpg.org, relay.example.com:7000 , wss://alt.example.net/ws");
	assert(custom_relays.size() == 3);

	std::vector<SavedServerEntry> list = {
		{ " Home, LAN ", "192.168.1.5:6500", "" },
		{ "", "[::1]:7777", " pw|123, " },
		{ "Web", "wss://play.example.com/mp", "s3cr3t" },
	};
	auto parsed = ParseSavedServerList(SerializeSavedServerList(list));
	assert(parsed.size() == 3);
	assert(parsed[0].name == " Home, LAN " && parsed[0].endpoint == "192.168.1.5:6500" && parsed[0].password.empty());
	assert(parsed[1].name.empty() && parsed[1].endpoint == "[::1]:7777" && parsed[1].password == " pw|123, ");
	assert(parsed[2].name == "Web" && parsed[2].endpoint == "wss://play.example.com/mp" && parsed[2].password == "s3cr3t");
	assert(FormatSavedServerDisplay(parsed[0]) == " Home, LAN  [192.168.1.5:6500]");
}

static void TestProtocol() {
	assert(PROTOCOL_VERSION == 12);

	{
		BinaryWriter bad;
		assert(!bad.WriteStr(std::string_view("a\0b", 3)));
		assert(!bad.WriteStr("\xff\xfe"));
	}

	{
		std::vector<uint8_t> huge(HARD_MAX_FRAME_BYTES + 1, 0x41);
		assert(BuildFrame(Opcode::C2S_CHAT, huge).empty());
	}

	assert(TruncateCommandCodes("10110,10200-10250,!10220", 18) == "10110,10200-10250");

	assert(CustomEventPayloadLimit(HARD_MAX_FRAME_BYTES, "easyrpg:cmd") < HARD_MAX_FRAME_BYTES);
	assert(RoomKVValueLimit(HARD_MAX_FRAME_BYTES, "ns", "key") < HARD_MAX_FRAME_BYTES);

	{
		FrameAccumulator acc;
		acc.SetMaxFrameBytes(0);
		assert(acc.GetMaxFrameBytes() == HARD_MAX_FRAME_BYTES);
		auto hb = BuildFrame(Opcode::C2S_HEARTBEAT, {0, 0, 0, 1});
		std::vector<DecodedFrame> out;
		assert(acc.Feed(hb.data(), hb.size(), out) == FrameAccumulator::Status::FrameReady);
		assert(out.size() == 1 && out[0].opcode == Opcode::C2S_HEARTBEAT);
	}

	{
		std::vector<uint8_t> pkt;
		assert(!EncodeVarPacket(std::vector<int32_t>(256, 0), "", pkt));
		assert(!EncodeVarPacket({1}, std::string(MAX_VAR_PACKET_STR_BYTES + 1, 'a'), pkt));
		assert(EncodeVarPacket({10, -20}, "tag", pkt));
		std::vector<int32_t> vals;
		std::string s;
		assert(DecodeVarPacket(pkt.data(), pkt.size(), vals, &s, 16));
		assert(vals.size() == 2 && vals[0] == 10 && vals[1] == -20 && s == "tag");
		pkt.push_back(0x99);
		assert(!DecodeVarPacket(pkt.data(), pkt.size(), vals, &s, 16));
	}

	{
		MsgWelcome w_in;
		w_in.player_id = 42;
		w_in.protocol_features = ALL_PROTOCOL_FEATURES;
		w_in.reconnect_token = "reconn-tok-123";
		w_in.rebound_lobby_id = 7;
		w_in.limits.report_rate_per_min = 4;
		w_in.limits.battle_anim_ids = "1,5,9";
		w_in.policy.picture_limit = 500;
		w_in.policy.chat_max_bytes = 400;
		w_in.limits.presets.push_back({"custom", "Custom", w_in.policy});
		BinaryWriter bw;
		assert(EncodeWelcome(bw, w_in));
		BinaryReader br(bw.Data().data(), bw.Data().size());
		MsgWelcome w_out;
		assert(DecodeWelcome(br, w_out));
		assert(w_out.player_id == 42 && w_out.rebound_lobby_id == 7 && w_out.reconnect_token == "reconn-tok-123");
		assert(w_out.limits.battle_anim_ids == "1,5,9" && w_out.policy.picture_limit == 500);
		assert(w_out.limits.presets.size() == 1 && w_out.limits.presets[0].id == "custom");
	}

	{
		BinaryWriter fw;
		EncodeFlashParams(fw, FlashParams{99, -5, 10, 40, 12});
		BinaryReader fr(fw.Data().data(), fw.Data().size());
		FlashParams fp;
		assert(DecodeFlashParams(fr, fp) && fp.r == 31 && fp.g == 0 && fp.b == 10 && fp.power == 31 && fp.frames == 12);

		MsgPictureShow ps_in;
		ps_in.pic_id = 3;
		ps_in.name = "spin";
		ps_in.transform.effect_mode = 3;
		ps_in.transform.effect_power = 720;
		ps_in.rotation_milli = 183500;
		ps_in.waver = 128;
		BinaryWriter pw;
		assert(EncodePictureShow(pw, ps_in, false));
		BinaryReader pr(pw.Data().data(), pw.Data().size());
		MsgPictureShow ps_out;
		assert(DecodePictureShow(pr, ps_out, false));
		assert(ps_out.transform.effect_power == 720 && ps_out.rotation_milli == 183500 && ps_out.waver == 128);
	}

	{
		MsgServerInfo si;
		si.protocol_version = PROTOCOL_VERSION;
		si.protocol_features = ALL_PROTOCOL_FEATURES;
		si.server_features = SRV_MULTI_GAME | SRV_WEB_GM;
		si.server_name = "Relay";
		si.max_clients = 256;
		si.gm_url = "https://gm.example.org";
		BinaryWriter bw;
		assert(EncodeServerInfo(bw, si));
		BinaryReader br(bw.Data().data(), bw.Data().size());
		MsgServerInfo out;
		assert(DecodeServerInfo(br, out) && out.gm_url == "https://gm.example.org" && out.max_clients == 256);
	}
	{
		MsgError me{77, static_cast<uint8_t>(OpContext::LobbyJoin), ErrCode::BadPassword, 5, "Wrong password"};
		BinaryWriter bw;
		assert(EncodeError(bw, me));
		BinaryReader br(bw.Data().data(), bw.Data().size());
		MsgError out;
		assert(DecodeError(br, out) && out.request_id == 77 && out.code == ErrCode::BadPassword && out.retry_after_sec == 5);
	}
	{
		MsgRPCResult rr{88, static_cast<uint8_t>(OpContext::GameQuery), {1, 0, 1}, {1, 2, 3}};
		BinaryWriter bw;
		assert(EncodeRPCResult(bw, rr));
		BinaryReader br(bw.Data().data(), bw.Data().size());
		MsgRPCResult out;
		assert(DecodeRPCResult(br, out) && out.request_id == 88 && out.payload.size() == 3);
	}

	assert(IsValidUtf8("hello"));
	assert(IsValidUtf8("\xE3\x81\x82"));
	assert(IsValidUtf8("\xF0\x9F\x98\x80"));
	assert(!IsValidUtf8("\xFF\xFE"));
	assert(!IsValidUtf8("\xC0\xAF"));
	assert(!IsValidUtf8(std::string_view("a\0b", 3)));
	assert(!IsValidUtf8("\xED\xA0\x80"));
}

static void TestWhitelistAndConfig() {
	auto items = ParseEscapedCsv("hud\\,main, bg\\\\tile , trailing\\", true);
	assert(items.size() == 3 && items[0] == "hud,main" && items[1] == "bg\\tile");

	auto flt = EventCommandFilter::Parse("10110, 10200-10250, !10220, 100-200-300");
	assert(flt.IsAllowed(10110) && flt.IsAllowed(10200) && flt.IsAllowed(10250));
	assert(!flt.IsAllowed(10220) && !flt.IsAllowed(100) && !flt.IsAllowed(10999));

	auto ceil_flt = EventCommandFilter::Parse("10110, 10210-10230");
	assert(flt.Intersect(ceil_flt).CanonicalString() == "10110,10210-10219,10221-10230");

	assert(IsSafeAssetName("foo..bar.png") && !IsSafeAssetName("../evil.png") && !IsSafeAssetName("a:b.png"));
	assert(IsSafeSoundName("sfx/Bell.wav") && !IsSafeSoundName("../x.wav") && !IsSafeSoundName("hack.script"));
	assert(IsServerOnlyNamespace("srv:lock:a") && IsServerOnlyNamespace("sys:peer_leave") && IsServerOnlyNamespace("easyrpg:cmd"));
	assert(!IsServerOnlyNamespace("own:42") && IsOwnNamespace("own:42") && IsReservedNamespace("own:42"));
	assert(MAX_SPRITESHEET_DIM == 64 && MAX_SPRITESHEET_FRAME == 4095);
	assert(ResolveGmUrl("127.0.0.1:6500", "", 0, false).empty());
	assert(ResolveGmUrl("127.0.0.1:6500", "https://gm.example.org:9443/panel", 0, false) == "https://gm.example.org:9443/panel");
	assert(ResolveGmUrl("example.com:7777", "", SRV_WEB_GM, false) == "http://example.com:7777/gm");
	assert(ResolveGmUrl("wss://example.com/ws", "", SRV_WEB_GM, true) == "https://example.com/ws/gm");
	assert(AppendGmCredentials("https://gm.example.org/gm#old", "AB 12", "k&y") == "https://gm.example.org/gm#code=AB%2012&key=k%26y");

	auto nrf = NameRuleFilter::Parse("*, !1, !abc, !secret_*");
	assert(nrf.IsAllowed("Hero") && nrf.IsAllowed("2") && !nrf.IsAllowed("1") && !nrf.IsAllowed("ABC") && !nrf.IsAllowed("secret_cg"));

	RoomPolicy rp;
	rp.allow_pictures = true;
	rp.pictures = "*, !blocked_*";
	rp.picture_ids_rules = "ui_=1-10;ui_hud_=1-3;*=1-50";
	rp.allow_custom_events = true;
	rp.custom_channels = "mg:*, ChatPing, !mg:secret";
	rp.allow_se = true;
	rp.sounds = "*, !loud";
	rp.allow_battle_anims = true;
	rp.battle_anim_ids = "1-10, !5";
	rp.sp_maps = "10-20, !15";
	WhitelistPolicy pol(rp);
	assert(pol.IsPictureNameAllowed("heropic") && !pol.IsPictureNameAllowed("blocked_cg"));
	assert(pol.IsPictureIdAllowed("ui_hud_hp", 2) && !pol.IsPictureIdAllowed("ui_hud_hp", 5));
	assert(pol.IsPictureIdAllowed("ui_menu", 8) && !pol.IsPictureIdAllowed("ui_menu", 15));
	assert(pol.IsPictureIdAllowed("bg_forest", 40) && !pol.IsPictureIdAllowed("bg_forest", 60));
	assert(pol.IsCustomChannelAllowed("MG:score") && pol.IsCustomChannelAllowed("chatping") && !pol.IsCustomChannelAllowed("mg:secret"));
	assert(pol.IsSoundAllowed("sfx/Bell") && !pol.IsSoundAllowed("loud") && !pol.IsSoundAllowed("hack.script"));
	assert(pol.IsBattleAnimAllowed(3) && !pol.IsBattleAnimAllowed(5) && !pol.IsBattleAnimAllowed(11));
	assert(pol.IsMapExcluded(10) && !pol.IsMapExcluded(15) && pol.IsMapExcluded(20));

	std::istringstream ini_ss("[EasyRPG_Multiplayer]\nAcceptRemoteCommands=1\nRenderPeerBattleAnims=0\nFixedMapPicsOnly=1\nChatFilterMask=11\nChatShowIds=1\n");
	lcf::INIReader ini(ini_ss);
	Game_ConfigMultiplayer mp;
	mp.FromIni(ini);
	assert(mp.accept_remote_commands.Get());
	assert(!mp.render_peer_battle_anims.Get());
	assert(mp.fixed_map_pics_only.Get());
	assert(mp.chat_filter_mask.Get() == 11);
	assert(mp.chat_show_ids.Get());
}

static void TestChatFilterAndSyncHelpers() {
	assert(SanitizeChatText("  hi\r\n\x1b[31m\xC2\x85\xE2\x80\x8B\xE2\x80\xAEworld\x7f\xff  ") == "hi[31mworld");
	assert(SanitizeChatText("   \t\n  ").empty());
	uint8_t mode = 0;
	assert(ParsePrivacyMode("solo", mode) && mode == PRIVACY_HIDE_ALL);
	assert(ParsePrivacyMode("party", mode) && mode == PRIVACY_HIDE_STRANGERS);
	assert(ParsePrivacyMode("all", mode) && mode == 0);

	assert(FloorDiv(0, 48) == 0 && FloorDiv(-1, 48) == -1 && FloorDiv(-49, 48) == -2);

	FlashCoalescer fc;
	FlashParams A{31, 0, 0, 20, 6}, B{0, 31, 0, 25, 8}, out;
	fc.QueueLocalFlash(A);
	fc.QueueLocalFlash(B);
	auto m = fc.FlushTick(out);
	assert(m.has_value() && *m == FlashMode::ONCE && out == B);
	assert(!fc.FlushTick(out).has_value());
	fc.QueueLocalFlash(B);
	m = fc.FlushTick(out);
	assert(m.has_value() && *m == FlashMode::REPEATING_START && out == B);

	std::deque<StepCommand> q;
	PushStepCommand(q, {StepCommand::Kind::Step, 1, 0}, 3);
	PushStepCommand(q, {StepCommand::Kind::Jump, 3, 0}, 3);
	PushStepCommand(q, {StepCommand::Kind::Step, 4, 0}, 3);
	PushStepCommand(q, {StepCommand::Kind::Step, 5, 0}, 3);
	assert(q.size() == 3 && q[0].kind == StepCommand::Kind::Jump && q[0].x == 3);
	// Queued VisualState/Facing stay in order across steps and survive Teleport pruning.
	PushStepCommand(q, {StepCommand::Kind::VisualState, 0, 0, 2, ActorVisualState{0, ACTOR_FLAG_FACING_LOCKED}}, 3);
	PushStepCommand(q, {StepCommand::Kind::Teleport, 10, 10}, 3);
	assert(q.size() == 2 && q[0].kind == StepCommand::Kind::VisualState && q[1].kind == StepCommand::Kind::Teleport);
}

static void TestGoldenVectors() {
#ifdef MP_GOLDEN_VECTORS_DIR
	const std::string dir = MP_GOLDEN_VECTORS_DIR;
	if (auto vp = ReadBinaryFile(dir + "/varpacket.bin"); !vp.empty()) {
		std::vector<int32_t> vals;
		std::string s;
		assert(DecodeVarPacket(vp.data(), vp.size(), vals, &s));
		assert(vals.size() == 3 && vals[0] == 1 && vals[1] == -2 && vals[2] == 300 && s == "golden");
		std::vector<uint8_t> re;
		assert(EncodeVarPacket(vals, s, re) && re == vp);
		std::cout << "[golden] varpacket.bin OK\n";
	}
	if (auto rl = ReadBinaryFile(dir + "/relay_limits.bin"); !rl.empty()) {
		BinaryReader br(rl.data(), rl.size());
		RelayLimits lim;
		assert(DecodeRelayLimits(br, lim));
		assert(lim.report_rate_per_min == 4 && lim.battle_anim_ids == "1,5" && lim.sp_maps == "3");
		BinaryWriter bw;
		assert(EncodeRelayLimits(bw, lim) && bw.Data() == rl);
		std::cout << "[golden] relay_limits.bin OK\n";
	}
	if (auto rp = ReadBinaryFile(dir + "/room_policy.bin"); !rp.empty()) {
		BinaryReader br(rp.data(), rp.size());
		RoomPolicy pol;
		assert(DecodeRoomPolicy(br, pol));
		assert(pol.picture_limit == 500 && pol.chat_max_bytes == 400 && pol.join_message_fmt == "{name} joined");
		BinaryWriter bw;
		assert(EncodeRoomPolicy(bw, pol) && bw.Data() == rp);
		std::cout << "[golden] room_policy.bin OK\n";
	}
#endif
}

int main() {
	TestNetAddress();
	TestRelayAndSavedServers();
	TestProtocol();
	TestWhitelistAndConfig();
	TestChatFilterAndSyncHelpers();
	TestGoldenVectors();
	std::cout << "All multiplayer client tests passed.\n";
	return 0;
}
