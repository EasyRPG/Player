#ifndef EP_MULTIPLAYER_PROTOCOL_H
#define EP_MULTIPLAYER_PROTOCOL_H

#include <cstdint>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>
#include "string_view.h"

namespace Multiplayer {

constexpr uint16_t PROTOCOL_VERSION = 12;
constexpr uint32_t HARD_MAX_FRAME_BYTES = 16384;
constexpr size_t FRAME_HEADER_BYTES = 5;
constexpr uint32_t DEFAULT_HEARTBEAT_MS = 3000;
constexpr uint32_t DEFAULT_READ_TIMEOUT_MS = 6000;
constexpr size_t MAX_OUTBOUND_FRAMES = 512;

constexpr size_t MAX_DISPLAY_NAME_BYTES = 128;
constexpr size_t MAX_SPRITE_NAME_BYTES = 512;
constexpr size_t MAX_SYSTEM_NAME_BYTES = 512;
constexpr size_t MAX_PIC_NAME_BYTES = 512;
constexpr uint16_t MAX_PIC_ID = 65535;
constexpr uint16_t MAX_FLASH_FRAMES = 3600;
constexpr int32_t MIN_FLASH_VAL = 0;
constexpr int32_t MAX_FLASH_VAL = 31;
constexpr uint8_t MAX_TRANSPARENCY = 7;
constexpr uint8_t MAX_VEHICLE_TYPE = 3;
constexpr uint8_t MAX_ALTITUDE = 32;
constexpr uint8_t MIN_MOVE_SPEED = 1;
constexpr uint8_t MAX_MOVE_SPEED = 6;
constexpr uint8_t MIN_MOVE_FREQUENCY = 1;
constexpr uint8_t MAX_MOVE_FREQUENCY = 8;
constexpr uint8_t MAX_ANIM_TYPE = 6;
constexpr uint8_t MAX_LAYER = 2;
constexpr uint8_t MAX_ORIGIN = 8;
constexpr uint16_t MAX_SPRITESHEET_DIM = 64;
constexpr uint16_t MAX_SPRITESHEET_FRAME = 4095;
constexpr uint16_t MAX_SPRITE_FRAME = MAX_SPRITESHEET_FRAME;
constexpr int16_t MIN_PIC_DURATION = -18000;
constexpr int16_t MAX_PIC_DURATION = 18000;
constexpr int32_t MIN_ROTATION_MILLI = -360000;
constexpr int32_t MAX_ROTATION_MILLI = 360000;
constexpr int32_t MAX_WAVER = 255;
constexpr int32_t MIN_MAP_COORD = 0;
constexpr int32_t MAX_MAP_COORD = 512;
constexpr int16_t MIN_SPRITE_INDEX = -1;
constexpr int16_t MAX_SPRITE_INDEX = 8;
constexpr int32_t MIN_PIC_POS = -16384;
constexpr int32_t MAX_PIC_POS = 16384;
constexpr int32_t MIN_PIC_MAP_POS = -1048576;
constexpr int32_t MAX_PIC_MAP_POS = 1048576;
constexpr int32_t MIN_PIC_MAGNIFY = 0;
constexpr int32_t MAX_PIC_MAGNIFY = 2000;
constexpr int32_t MAX_PIC_TRANS = 100;
constexpr int32_t MAX_PIC_TONE = 200;
constexpr uint8_t MAX_PIC_EFFECT_MODE = 3;
constexpr int32_t MIN_PIC_EFFECT_POWER = -36000;
constexpr int32_t MAX_PIC_EFFECT_POWER = 36000;
constexpr uint8_t MAX_PIC_FLIP_FLAGS = 3;
constexpr uint8_t MAX_PIC_BLEND_MODE = 3;
constexpr uint8_t MAX_PIC_MAP_LAYER = 10;

constexpr size_t MAX_CSV_VEC_ENTRIES = 256;
constexpr size_t MAX_CSV_VEC_ITEM_BYTES = 256;
constexpr size_t MAX_PICTURE_IDS_BYTES = 2048;
constexpr size_t MAX_FILTER_PATTERNS = 256;
constexpr size_t MAX_FILTER_PATTERN_BYTES = 512;
constexpr size_t MAX_PARTY_MEMBERS = 64;
constexpr size_t MAX_LOBBY_LIST_ENTRIES = 256;
constexpr size_t MAX_VAR_PACKET_STR_BYTES = 4096;
constexpr size_t MAX_RULE_STRING_BYTES = 2048;
constexpr size_t MAX_ROOM_PRESETS = 32;

enum ProtocolFeatures : uint32_t {
	FEAT_CHUNKED_SNAPSHOTS = 1u << 0,
	FEAT_TYPED_RPCS = 1u << 1,
	FEAT_RECONNECT_TOKENS = 1u << 2,
	FEAT_POLICY_SPLIT = 1u << 3,
	FEAT_DYNAMIC_PRESETS = 1u << 4,
	ALL_PROTOCOL_FEATURES = FEAT_CHUNKED_SNAPSHOTS | FEAT_TYPED_RPCS | FEAT_RECONNECT_TOKENS | FEAT_POLICY_SPLIT | FEAT_DYNAMIC_PRESETS,
};

enum ServerFeatures : uint32_t {
	SRV_MULTI_GAME = 1u << 0,
	SRV_SINGLE_GAME = 1u << 1,
	SRV_WEB_GM = 1u << 2,
	SRV_ROOM_KV = 1u << 3,
	SRV_CUSTOM_EVENTS = 1u << 4,
	SRV_BATTLE_ANIMS = 1u << 5,
	SRV_OPER_ENABLED = 1u << 6,
	SRV_OPER_REQUIRES_TLS = 1u << 7,
	SRV_HOST_FILTER_LITERAL = 1u << 8,
};

enum ClientCaps : uint32_t {
	CAP_PICTURES = 1u << 0,
	CAP_SE = 1u << 1,
	CAP_BATTLE_ANIMS = 1u << 2,
	CAP_CUSTOM_EVENTS = 1u << 3,
	CAP_ROOM_KV = 1u << 4,
	ALL_CLIENT_CAPS = CAP_PICTURES | CAP_SE | CAP_BATTLE_ANIMS | CAP_CUSTOM_EVENTS | CAP_ROOM_KV,
};

enum class Opcode : uint8_t {
	C2S_HELLO = 0x01,
	S2C_WELCOME = 0x02,
	S2C_REJECT = 0x03,
	C2S_HEARTBEAT = 0x04,
	S2C_HEARTBEAT = 0x05,
	C2S_SERVER_PROBE = 0x06,
	S2C_SERVER_INFO = 0x07,
	C2S_OPER_AUTH = 0x08,
	S2C_ERROR = 0x09,
	S2C_RPC_RESULT = 0x0A,

	C2S_ROOM_JOIN = 0x10,
	S2C_ROOM_ENTER = 0x11,
	S2C_PLAYER_JOIN = 0x12,
	S2C_PLAYER_LEAVE = 0x13,
	C2S_RENAME = 0x14,
	S2C_PLAYER_RENAME = 0x15,
	S2C_ROOM_READY = 0x16,
	C2S_UPDATE_CAPS = 0x17,
	C2S_ROOM_LEAVE = 0x18,
	S2C_ROOM_MODE = 0x19,
	S2C_ROOM_SNAPSHOT = 0x1A,

	C2S_MOVE = 0x20,
	S2C_PLAYER_MOVE = 0x21,
	C2S_JUMP = 0x23,
	S2C_PLAYER_JUMP = 0x24,
	C2S_FACING = 0x25,
	S2C_PLAYER_FACING = 0x26,
	C2S_SPEED = 0x27,
	S2C_PLAYER_SPEED = 0x28,
	C2S_SPRITE = 0x29,
	S2C_PLAYER_SPRITE = 0x2A,
	C2S_ACTOR_STATE = 0x2B,
	S2C_PLAYER_ACTOR_STATE = 0x2C,
	C2S_SYSTEM_GRAPHIC = 0x2D,
	S2C_PLAYER_SYSTEM_GRAPHIC = 0x2E,

	C2S_CHAT = 0x30,
	S2C_CHAT = 0x31,
	S2C_OPER_STATUS = 0x32,
	S2C_CHAT_HISTORY = 0x34,
	C2S_PRIVACY_SET = 0x38,
	S2C_PARTY_UPDATE = 0x3A,

	C2S_PLAY_SE = 0x40,
	S2C_PLAYER_SE = 0x41,
	C2S_FLASH = 0x42,
	S2C_PLAYER_FLASH = 0x43,
	C2S_BATTLE_ANIM = 0x44,
	S2C_PLAYER_BATTLE_ANIM = 0x45,

	C2S_PICTURE_SHOW = 0x50,
	S2C_PLAYER_PICTURE_SHOW = 0x51,
	C2S_PICTURE_MOVE = 0x52,
	S2C_PLAYER_PICTURE_MOVE = 0x53,
	C2S_PICTURE_ERASE = 0x54,
	S2C_PLAYER_PICTURE_ERASE = 0x55,
	S2C_PICTURE_SNAPSHOT = 0x56,

	C2S_CUSTOM_EVENT = 0x60,
	S2C_CUSTOM_EVENT = 0x61,
	C2S_ROOM_KV_SET = 0x62,
	C2S_ROOM_KV_DELETE = 0x63,
	S2C_ROOM_KV_UPDATE = 0x64,
	S2C_ROOM_KV_SYNC = 0x65,
	S2C_SERVER_STATS = 0x66,
	S2C_POLICY_UPDATE = 0x67,

	C2S_LOBBY_LIST = 0x70,
	S2C_LOBBY_LIST = 0x71,
	C2S_LOBBY_CREATE = 0x72,
	C2S_LOBBY_JOIN = 0x73,
	C2S_LOBBY_LEAVE = 0x74,
	S2C_LOBBY_INFO = 0x75,
	C2S_LOBBY_UPDATE_RULES = 0x76,
	C2S_LOBBY_UPDATE_SETTINGS = 0x77,
	S2C_LOBBY_HOST_KEY = 0x79,
	S2C_LOBBY_HOST_TOKEN = 0x7A,
	S2C_LOBBY_STATS = 0x7B,
	C2S_LOBBY_CLOSE = 0x7C,
	S2C_LOBBY_MEMBERS = 0x7D,

	C2S_GAME_MOD_PLAYER = 0x80,
	C2S_GAME_BROADCAST = 0x81,
	C2S_GAME_QUERY = 0x82,
	C2S_ROOM_MOD = 0x83,
	C2S_PARTY_OP = 0x84,
	C2S_BLOCK_OP = 0x85,
	C2S_REPORT_SUBMIT = 0x86,
	C2S_ADMIN_CMD = 0x87,
	S2C_REPORT_NOTICE = 0x88,
};

enum class ServerMode : uint8_t {
	MULTI_GAME = 0,
	SINGLE_GAME = 1,
};

enum class SenderRole : uint8_t {
	Player = 0,
	CoHost = 1,
	GameHost = 2,
	RelayAdmin = 3,
	System = 4,
};

enum class OpContext : uint8_t {
	Generic = 0,
	LobbyCreate = 1,
	LobbyJoin = 2,
	LobbyRules = 3,
	LobbySettings = 4,
	LobbyLeave = 5,
	LobbyClose = 6,
	OperAuth = 7,
	Rename = 8,
	RoomJoin = 9,
	Privacy = 10,
	CustomEvt = 11,
	RoomKV = 12,
	GameMod = 13,
	Broadcast = 14,
	GameQuery = 15,
	RoomMod = 16,
	PartyOp = 17,
	BlockOp = 18,
	Report = 19,
	AdminCmd = 20,
	LobbyList = 21,
};

enum class ErrCode : uint16_t {
	Invalid = 1,
	NotFound = 2,
	Full = 3,
	BadPassword = 4,
	RateLimited = 5,
	PermissionDenied = 6,
	Ambiguous = 7,
	LockedOut = 8,
	NameReserved = 9,
	NameInUse = 10,
	Filtered = 11,
	QuotaExceeded = 12,
	DisabledByPolicy = 13,
	Muted = 14,
	Banned = 15,
	Cooldown = 16,
	NotInLobby = 17,
	NotInMap = 18,
	SingleGameMode = 19,
	Internal = 20,
};

enum class RejectReason : uint8_t {
	SERVER_FULL = 1,
	VERSION_MISMATCH = 2,
	BAD_PASSWORD = 3,
	SERVER_SHUTDOWN = 4,
	PROTOCOL_ERROR = 5,
	RATE_LIMITED = 6,
	BAD_HANDSHAKE = 7,
	KICKED = 8,
};

enum LobbySettingsMask : uint16_t {
	SET_MASK_NAME = 1u << 0,
	SET_MASK_GAME_NAME = 1u << 1,
	SET_MASK_TOPIC = 1u << 2,
	SET_MASK_IS_PUBLIC = 1u << 3,
	SET_MASK_PASSWORD = 1u << 4,
	SET_MASK_MAX_PLAYERS = 1u << 5,
	SET_MASK_SHARE_CODE = 1u << 6,
	SET_MASK_ROTATE_CODE = 1u << 7,
	SET_MASK_ROTATE_HOST_KEY = 1u << 8,
};

enum GameModAction : uint8_t {
	MOD_ACTION_KICK = 1,
	MOD_ACTION_BAN = 2,
	MOD_ACTION_TEMPBAN = 3,
	MOD_ACTION_UNBAN = 4,
	MOD_ACTION_MUTE = 5,
	MOD_ACTION_TEMPMUTE = 6,
	MOD_ACTION_UNMUTE = 7,
	MOD_ACTION_SET_COHOST = 8,
	MOD_ACTION_REMOVE_COHOST = 9,
	MOD_ACTION_TRANSFER_HOST = 10,
};

enum GameQueryKind : uint8_t {
	QUERY_WHO = 1,
	QUERY_WHOIS = 2,
	QUERY_MAPS = 3,
	QUERY_BLOCKLIST = 4,
	QUERY_PARTY_LIST = 5,
	QUERY_PARTY_INFO = 6,
	QUERY_ROOM_BANS = 7,
	QUERY_ROOM_MUTES = 8,
	QUERY_ROOM_REPORTS = 9,
	QUERY_ROOM_KV_LOCKS = 10,
	QUERY_AUDIT_LOG = 11,
};

enum RoomModAction : uint8_t {
	ROOM_MOD_SET_MODE = 1,
	ROOM_MOD_GET_MODE = 2,
	ROOM_MOD_UNLOCK_SRV_LOCK = 3,
	ROOM_MOD_DEL_KV = 4,
};

enum PartyOpAction : uint8_t {
	PARTY_OP_CREATE = 1,
	PARTY_OP_JOIN = 2,
	PARTY_OP_LEAVE = 3,
	PARTY_OP_KICK = 4,
	PARTY_OP_TRANSFER = 5,
	PARTY_OP_DESC = 6,
	PARTY_OP_PASS = 7,
	PARTY_OP_DISBAND = 8,
};

enum BlockOpAction : uint8_t {
	BLOCK_OP_BLOCK = 1,
	BLOCK_OP_UNBLOCK = 2,
};

enum AdminCmdTarget : uint8_t {
	ADMIN_TARGET_SERVER = 1,
	ADMIN_TARGET_GAME = 2,
	ADMIN_TARGET_ROOM = 3,
	ADMIN_TARGET_PLAYER = 4,
};

enum LobbyMembersConstants : uint8_t {
	LOBBY_MEMBERS_SNAPSHOT = 0,
	LOBBY_MEMBERS_DELTA = 1,
	MEMBER_OP_DEL = 0,
	MEMBER_OP_UPSERT = 1,
};

enum ActorStateFlags : uint8_t {
	ACTOR_FLAG_HIDDEN = 1u << 0,
	ACTOR_FLAG_ANIM_PAUSED = 1u << 1,
	ACTOR_FLAG_FACING_LOCKED = 1u << 2,
};

enum PrivacyFlags : uint8_t {
	PRIVACY_HIDE_STRANGERS = 1u << 0,
	PRIVACY_HIDE_ALL = 1u << 1,
	PRIVACY_HIDE_PARTY = 1u << 3,
};

enum class ChatChannel : uint8_t { LOCAL = 1, GLOBAL = 2, PARTY = 3 };
enum class ChatType : uint8_t { SERVER_INFO = 0, PLAYER_CHAT = 1, SERVER_MOTD = 2, SERVER_ALERT = 3, SERVER_JOIN_LEAVE = 4 };
enum class FlashMode : uint8_t { ONCE = 0, REPEATING_START = 1, REPEATING_STOP = 2 };
enum class Audience : uint8_t { ROOM = 1, GLOBAL = 2, PLAYER = 3 };
enum class KvOp : uint8_t { DEL = 0, SET = 1 };

struct ChunkHeader {
	uint32_t stream_id = 0;
	uint16_t chunk_index = 0;
	uint16_t chunk_total = 1;
};

struct ActorVisualState {
	uint8_t transparency = 0;
	uint8_t flags = 0;
	uint8_t anim_type = 0;
	uint8_t move_frequency = 3;
	uint8_t vehicle_type = 0;
	uint8_t altitude = 0;
	uint8_t layer = 1;

	bool IsHidden() const { return (flags & ACTOR_FLAG_HIDDEN) != 0; }
	bool IsAnimPaused() const { return (flags & ACTOR_FLAG_ANIM_PAUSED) != 0; }
	bool IsFacingLocked() const { return (flags & ACTOR_FLAG_FACING_LOCKED) != 0; }
	bool operator==(const ActorVisualState& o) const {
		return transparency == o.transparency && flags == o.flags
			&& anim_type == o.anim_type && move_frequency == o.move_frequency
			&& vehicle_type == o.vehicle_type && altitude == o.altitude
			&& layer == o.layer;
	}
	bool operator!=(const ActorVisualState& o) const { return !(*this == o); }
};

struct PicTransform {
	int32_t position_x = 0;
	int32_t position_y = 0;
	int32_t map_x = 0;
	int32_t map_y = 0;
	int32_t magnify = 100;
	int32_t magnify_height = 100;
	int32_t top_trans = 0;
	int32_t bottom_trans = 0;
	int32_t red = 100;
	int32_t green = 100;
	int32_t blue = 100;
	int32_t saturation = 100;
	uint8_t effect_mode = 0;
	int32_t effect_power = 0;
	uint8_t flip_flags = 0;
	uint8_t blend_mode = 0;
	uint8_t map_layer = 7;
	uint8_t pic_flags = 0;
	uint16_t spritesheet_cols = 1;
	uint16_t spritesheet_rows = 1;
	uint16_t spritesheet_frame = 0;
	uint8_t spritesheet_speed = 0;
	uint8_t spritesheet_play_once = 0;
	uint8_t origin = 0;
};

struct FlashParams {
	int32_t r = 0, g = 0, b = 0, power = 0;
	uint16_t frames = 0;
	bool operator==(const FlashParams& o) const {
		return r == o.r && g == o.g && b == o.b && power == o.power && frames == o.frames;
	}
};

struct GameFingerprint {
	std::string game_name;
	std::string engine_version;
	std::string db_hash;
};

struct RoomPolicy {
	bool allow_pictures = true;
	uint16_t max_pictures_per_player = 200;
	uint16_t picture_limit = 65535;
	std::string pictures = "*";
	std::string picture_ids_rules;
	bool allow_se = true;
	uint16_t se_rate_per_sec = 60;
	std::string sounds = "*";
	bool allow_battle_anims = true;
	std::string battle_anim_ids = "*";
	bool allow_custom_events = true;
	bool allow_global_custom_events = true;
	std::string custom_channels = "*";
	uint32_t custom_max_payload_bytes = 4096;
	uint16_t custom_rate_per_sec = 60;
	bool allow_room_kv = true;
	std::string room_kv_namespaces = "*";
	uint16_t room_kv_max_keys = 512;
	uint32_t room_kv_max_value_bytes = 15872;
	bool allow_global_chat = true;
	uint16_t chat_max_bytes = 2048;
	uint16_t chat_rate_per_sec = 30;
	uint16_t global_chat_cooldown_sec = 0;
	uint16_t name_max_bytes = 128;
	std::string player_command_codes = "*";
	std::string sp_maps;
	bool announce_joins = true;
	bool announce_leaves = true;
	std::string join_message_fmt = "{name} (#{id}) joined";
	std::string leave_message_fmt = "{name} (#{id}) left";
	uint16_t kick_rejoin_cooldown_sec = 0;
	std::vector<std::string> reserved_names;
	std::vector<std::string> word_filter;
	std::vector<std::string> name_filter;
};

struct RoomPreset {
	std::string id;
	std::string label;
	RoomPolicy policy;
};

struct RelayLimits {
	bool allow_pictures = true;
	uint16_t max_pictures_per_player = 200;
	uint16_t picture_limit = 65535;
	std::string pictures = "*";
	std::string picture_ids_rules;
	bool allow_se = true;
	uint16_t se_rate_per_sec = 60;
	std::string sounds = "*";
	bool allow_battle_anims = true;
	std::string battle_anim_ids = "*";
	bool allow_custom_events = true;
	bool allow_global_custom_events = true;
	std::string custom_channels = "*";
	uint32_t custom_max_payload_bytes = 4096;
	uint16_t custom_rate_per_sec = 60;
	bool allow_room_kv = true;
	std::string room_kv_namespaces = "*";
	uint16_t room_kv_max_keys = 512;
	uint32_t room_kv_max_value_bytes = 15872;
	uint32_t max_kv_bytes_per_lobby = 0;
	bool allow_global_chat = true;
	uint16_t chat_max_bytes = 2048;
	uint16_t chat_rate_per_sec = 30;
	uint16_t global_chat_cooldown_sec = 0;
	uint16_t name_max_bytes = 128;
	uint16_t max_lobby_players = 65535;
	uint16_t max_parties_per_lobby = 256;
	uint16_t max_party_members = 64;
	uint16_t max_lobbies_per_ip = 4096;
	uint16_t reconnect_grace_sec = 45;
	uint16_t host_grace_sec = 60;
	uint16_t idle_room_ttl_sec = 300;
	uint16_t idle_lobby_ttl_sec = 600;
	uint16_t report_rate_per_min = 60;
	bool allow_color_tags_in_server_msg = true;
	std::string default_room_preset = "all_enabled";
	std::string player_command_codes = "*";
	std::string oper_command_codes = "*";
	std::string channel_command_codes;
	std::string oper_only_channels;
	std::string sp_maps;
	std::vector<RoomPreset> presets;
};

struct MsgHello {
	uint16_t protocol_version = PROTOCOL_VERSION;
	uint32_t protocol_features = ALL_PROTOCOL_FEATURES;
	std::string password;
	std::string display_name;
	uint32_t client_caps = 0;
	std::string reconnect_token;
	std::string host_token;
};

struct MsgServerInfo {
	uint16_t protocol_version = PROTOCOL_VERSION;
	uint32_t protocol_features = 0;
	uint32_t server_features = 0;
	uint8_t server_mode = 0;
	uint8_t requires_password = 0;
	std::string server_name;
	std::string banner;
	uint32_t online_players = 0;
	uint32_t max_clients = 0;
	uint16_t public_games = 0;
	std::string public_url;
	std::string gm_url;
	std::string terms_url;
};

struct MsgWelcome {
	uint32_t player_id = 0;
	uint32_t protocol_features = 0;
	uint32_t heartbeat_ms = DEFAULT_HEARTBEAT_MS;
	uint32_t read_timeout_ms = DEFAULT_READ_TIMEOUT_MS;
	uint32_t max_frame_bytes = HARD_MAX_FRAME_BYTES;
	std::string reconnect_token;
	uint32_t rebound_lobby_id = 0;
	RelayLimits limits;
	RoomPolicy policy;
	std::string server_name;
	uint8_t allow_server_color_tags = 1;
	uint8_t server_mode = 0;
};

struct MsgReject {
	uint8_t reason_code = 0;
	uint8_t reconnect_allowed = 0;
	std::string message;
};

struct MsgError {
	uint32_t request_id = 0;
	uint8_t op_context = 0;
	ErrCode code = ErrCode::Invalid;
	uint32_t retry_after_sec = 0;
	std::string message;
};

struct MsgRPCResult {
	uint32_t request_id = 0;
	uint8_t op_context = 0;
	ChunkHeader chunk;
	std::vector<uint8_t> payload;
};

struct MsgRoomJoin {
	uint32_t request_id = 0;
	int32_t room_id = 0;
	int32_t pos_x = 0, pos_y = 0;
	uint8_t facing = 2, speed = 4;
	ActorVisualState visual_state;
	std::string sprite_name;
	int16_t sprite_index = 0;
	std::string system_graphic;
};

struct MsgRoomEnter {
	int32_t room_id = 0;
	uint8_t moderated = 0;
	uint32_t total_online_players = 0;
	uint32_t game_online_players = 0;
};

struct MsgPlayerJoin {
	uint32_t player_id = 0;
	std::string name;
	int32_t pos_x = 0, pos_y = 0;
	uint8_t facing = 2, speed = 4;
	ActorVisualState visual_state;
	std::string sprite_name;
	int16_t sprite_index = 0;
	std::string system_graphic;
	uint8_t has_repeating_flash = 0;
	FlashParams repeating_flash;
};

struct MsgChatS2C {
	uint32_t sender_id = 0;
	uint8_t sender_role = 0;
	uint8_t type = 0, channel = 1;
	int32_t room_id = 0;
	std::string sender_name;
	std::string text;
	uint32_t msg_id = 0;
	int64_t timestamp = 0;
};

struct PartyMemberInfo {
	uint32_t player_id = 0;
	std::string name;
	int32_t room_id = -1;
};

struct MsgPartyUpdate {
	ChunkHeader chunk;
	uint32_t party_id = 0;
	std::string name;
	uint8_t is_public = 1;
	std::string description;
	uint32_t owner_id = 0;
	std::vector<PartyMemberInfo> members;
};

struct MsgPictureShow {
	uint32_t player_id = 0;
	uint16_t pic_id = 0;
	PicTransform transform;
	std::string name;
	uint8_t use_transparent_color = 0;
	uint8_t fixed_to_map = 0;
	int32_t rotation_milli = 0;
	int32_t waver = 0;
};

struct MsgPictureMove {
	uint32_t player_id = 0;
	uint16_t pic_id = 0;
	PicTransform transform;
	int16_t duration = 0;
};

struct MsgCustomEvent {
	uint32_t request_id = 0;
	uint32_t sender_id = 0;
	uint8_t audience = 1;
	uint32_t target_id = 0;
	int32_t room_id = 0;
	std::string channel;
	std::vector<uint8_t> payload;
};

struct MsgRoomKVUpdate {
	uint32_t sender_id = 0;
	uint8_t op = 0;
	std::string ns, key;
	std::vector<uint8_t> value;
};

struct KVEntry {
	std::string ns;
	std::string key;
	std::vector<uint8_t> value;
};

struct MsgRoomKVSync {
	int32_t room_id = 0;
	ChunkHeader chunk;
	std::vector<KVEntry> entries;
};

struct MsgRoomSnapshot {
	int32_t room_id = 0;
	ChunkHeader chunk;
	std::vector<MsgPlayerJoin> peers;
};

struct MsgPictureSnapshot {
	int32_t room_id = 0;
	ChunkHeader chunk;
	std::vector<MsgPictureShow> pics;
};

struct LobbyEntry {
	uint32_t lobby_id = 0;
	std::string code;
	std::string name;
	GameFingerprint fingerprint;
	uint8_t is_public = 1;
	uint8_t has_password = 0;
	uint16_t player_count = 0;
	uint16_t max_players = 10;
};

struct MsgLobbyListReq {
	uint32_t request_id = 0;
	uint16_t offset = 0;
	uint16_t limit = 50;
	std::string search;
	bool filter_by_fingerprint = false;
	GameFingerprint fingerprint;
};

struct MsgLobbyListChunk {
	uint32_t request_id = 0;
	ChunkHeader chunk;
	uint16_t total_count = 0;
	std::vector<LobbyEntry> entries;
};

struct MsgLobbyCreate {
	uint32_t request_id = 0;
	std::string name;
	GameFingerprint fingerprint;
	std::string password;
	uint8_t is_public = 1;
	uint8_t share_code = 1;
	uint16_t max_players = 10;
	std::string preset;
	std::string topic;
	RoomPolicy policy;
};

struct MsgLobbyJoin {
	uint32_t request_id = 0;
	std::string target;
	std::string password;
	std::string host_token;
};

struct MsgLobbyInfo {
	uint32_t lobby_id = 0;
	std::string code;
	std::string name;
	GameFingerprint fingerprint;
	uint8_t is_public = 1;
	uint8_t has_password = 0;
	uint8_t share_code = 1;
	uint16_t max_players = 10;
	std::string preset;
	RoomPolicy requested;
	RoomPolicy effective;
	std::vector<std::string> clamped_fields;
	std::string topic;
	std::vector<uint32_t> cohost_ids;
};

struct MsgLobbyStats {
	uint32_t lobby_id = 0;
	uint16_t player_count = 0;
	uint32_t owner_id = 0;
	uint8_t host_connected = 1;
};

struct LobbyMemberEntry {
	uint8_t op = MEMBER_OP_UPSERT;
	uint32_t player_id = 0;
	std::string name;
	uint8_t role = 0;
	uint8_t muted = 0;
	uint8_t is_oper = 0;
	int32_t room_id = -1;
};

struct MsgLobbyMembers {
	uint32_t lobby_id = 0;
	uint8_t mode = LOBBY_MEMBERS_SNAPSHOT;
	ChunkHeader chunk;
	std::vector<LobbyMemberEntry> entries;
};

struct MsgLobbyUpdateSettings {
	uint32_t request_id = 0;
	uint16_t field_mask = 0;
	std::string name;
	std::string game_name;
	std::string topic;
	uint8_t is_public = 1;
	std::string password;
	uint16_t max_players = 10;
	uint8_t share_code = 1;
};

struct MsgGameModPlayer {
	uint32_t request_id = 0;
	uint8_t action = 0;
	uint32_t target_player_id = 0;
	std::string token_or_ban_id;
	uint32_t duration_sec = 0;
	std::string reason;
};

struct MsgGameBroadcast {
	uint32_t request_id = 0;
	uint8_t kind = 0;
	std::string text;
};

struct MsgGameQuery {
	uint32_t request_id = 0;
	uint8_t kind = 0;
	uint32_t target_id = 0;
	std::string target_str;
	uint16_t offset = 0;
	uint16_t limit = 50;
};

struct MsgRoomMod {
	uint32_t request_id = 0;
	int32_t room_id = 0;
	uint8_t action = 0;
	uint8_t moderated = 0;
	std::string ns_or_lock;
	std::string key;
};

struct MsgPartyOp {
	uint32_t request_id = 0;
	uint8_t action = 0;
	uint32_t party_id = 0;
	uint32_t target_player_id = 0;
	std::string name_or_target;
	std::string password;
	std::string description;
};

struct MsgBlockOp {
	uint32_t request_id = 0;
	uint8_t action = 0;
	uint32_t target_player_id = 0;
	std::string target_str;
};

struct MsgReportSubmit {
	uint32_t request_id = 0;
	uint32_t target_player_id = 0;
	uint32_t msg_id = 0;
	std::string reason;
};

struct MsgReportNotice {
	uint32_t report_id = 0;
	uint32_t reporter_id = 0;
	std::string reporter_name;
	uint32_t target_id = 0;
	std::string target_name;
	uint32_t msg_id = 0;
	std::string msg_text;
	std::string reason;
	int64_t timestamp = 0;
};

struct MsgAdminCmd {
	uint32_t request_id = 0;
	uint8_t target_kind = 0;
	uint32_t lobby_id = 0;
	int32_t room_id = 0;
	uint32_t player_id = 0;
	std::string channel;
	std::vector<uint8_t> cmd_payload;
};

class BinaryWriter {
public:
	void WriteU8(uint8_t v);
	void WriteU16(uint16_t v);
	void WriteU32(uint32_t v);
	void WriteI16(int16_t v);
	void WriteI32(int32_t v);
	void WriteI64(int64_t v);
	bool WriteStr(std::string_view s);
	bool WriteBytes(const std::vector<uint8_t>& b);
	const std::vector<uint8_t>& Data() const { return buf; }
	std::vector<uint8_t> Take() { return std::move(buf); }
private:
	std::vector<uint8_t> buf;
};

class BinaryReader {
public:
	BinaryReader(const uint8_t* data, size_t size) : ptr(data), len(size) {}
	bool ReadU8(uint8_t& v);
	bool ReadU16(uint16_t& v);
	bool ReadU32(uint32_t& v);
	bool ReadI16(int16_t& v);
	bool ReadI32(int32_t& v);
	bool ReadI64(int64_t& v);
	bool ReadStr(std::string& s, size_t max_bytes = HARD_MAX_FRAME_BYTES);
	bool ReadBytes(std::vector<uint8_t>& b, size_t max_bytes = HARD_MAX_FRAME_BYTES);
	size_t Remaining() const { return len - pos; }
	bool AtEnd() const { return pos == len; }
private:
	const uint8_t* ptr;
	size_t len;
	size_t pos = 0;
};

inline bool IsCmdChannel(std::string_view ch) {
	return ch == "easyrpg:cmd" || StartsWith(ch, "easyrpg:cmd:");
}

inline size_t Utf8CodepointBytes(char32_t wc) {
	return (wc < 0x80u) ? 1u : (wc < 0x800u) ? 2u : (wc < 0x10000u) ? 3u : 4u;
}
inline uint32_t CustomEventPayloadLimit(uint32_t configured_max, std::string_view channel) {
	const uint32_t overhead = static_cast<uint32_t>(13u + channel.size());
	if (overhead >= HARD_MAX_FRAME_BYTES) return 0;
	const uint32_t wire_cap = HARD_MAX_FRAME_BYTES - overhead;
	return (configured_max < wire_cap) ? configured_max : wire_cap;
}
inline uint32_t RoomKVValueLimit(uint32_t configured_max, std::string_view ns, std::string_view key) {
	const uint32_t overhead = static_cast<uint32_t>(13u + ns.size() + key.size());
	if (overhead >= HARD_MAX_FRAME_BYTES) return 0;
	const uint32_t wire_cap = HARD_MAX_FRAME_BYTES - overhead;
	return (configured_max < wire_cap) ? configured_max : wire_cap;
}
bool IsValidUtf8(std::string_view s);
std::string TruncateUtf8Codepoints(std::string_view utf8, size_t max_codepoints);
std::string TruncateUtf8Bytes(std::string_view utf8, size_t max_bytes);
std::string TruncateCommandCodes(std::string_view s, size_t max_bytes);
std::vector<uint8_t> BuildFrame(Opcode op, const std::vector<uint8_t>& payload, uint32_t max_payload = HARD_MAX_FRAME_BYTES);
inline void ConsumeBufferPrefix(std::vector<uint8_t>& buf, size_t& read_offset) {
	if (read_offset == 0) return;
	if (read_offset == buf.size()) {
		if (buf.capacity() > 32768u) {
			std::vector<uint8_t>().swap(buf);
		} else {
			buf.clear();
		}
		read_offset = 0;
	} else if (read_offset > 4096u) {
		buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(read_offset));
		read_offset = 0;
	}
}

bool EncodeCmdPayload(BinaryWriter& w, int32_t code, std::string_view str, const std::vector<int32_t>& params);
bool DecodeCmdPayload(const std::vector<uint8_t>& payload, int32_t& out_code, std::string& out_str, std::vector<int32_t>& out_params);

void SanitizeActorVisualState(ActorVisualState& s);
void EncodeActorVisualState(BinaryWriter& w, const ActorVisualState& s);
bool DecodeActorVisualState(BinaryReader& r, ActorVisualState& s);
void ClampFlashParams(FlashParams& f);
void EncodeFlashParams(BinaryWriter& w, const FlashParams& f);
bool DecodeFlashParams(BinaryReader& r, FlashParams& f);
bool ValidatePicTransform(const PicTransform& t);
void ClampPicTransform(PicTransform& t);

bool EncodeChunkHeader(BinaryWriter& w, const ChunkHeader& h);
bool DecodeChunkHeader(BinaryReader& r, ChunkHeader& h);
bool EncodeGameFingerprint(BinaryWriter& w, const GameFingerprint& fp);
bool DecodeGameFingerprint(BinaryReader& r, GameFingerprint& fp);
bool EncodeRelayLimits(BinaryWriter& w, const RelayLimits& l);
bool DecodeRelayLimits(BinaryReader& r, RelayLimits& l);
bool EncodeRoomPolicy(BinaryWriter& w, const RoomPolicy& p);
bool DecodeRoomPolicy(BinaryReader& r, RoomPolicy& p);

bool EncodeHello(BinaryWriter& w, const MsgHello& m);
bool DecodeHello(BinaryReader& r, MsgHello& m);
bool EncodeServerInfo(BinaryWriter& w, const MsgServerInfo& m);
bool DecodeServerInfo(BinaryReader& r, MsgServerInfo& m);
bool EncodeWelcome(BinaryWriter& w, const MsgWelcome& m);
bool DecodeWelcome(BinaryReader& r, MsgWelcome& m);
bool EncodeReject(BinaryWriter& w, const MsgReject& m);
bool DecodeReject(BinaryReader& r, MsgReject& m);
bool EncodeError(BinaryWriter& w, const MsgError& m);
bool DecodeError(BinaryReader& r, MsgError& m);
bool EncodeRPCResult(BinaryWriter& w, const MsgRPCResult& m);
bool DecodeRPCResult(BinaryReader& r, MsgRPCResult& m);
bool EncodeRoomJoin(BinaryWriter& w, const MsgRoomJoin& m);
bool DecodeRoomJoin(BinaryReader& r, MsgRoomJoin& m);
void EncodeRoomEnter(BinaryWriter& w, const MsgRoomEnter& m);
bool DecodeRoomEnter(BinaryReader& r, MsgRoomEnter& m);
bool EncodePlayerJoin(BinaryWriter& w, const MsgPlayerJoin& m);
bool DecodePlayerJoin(BinaryReader& r, MsgPlayerJoin& m);
bool EncodeChatS2C(BinaryWriter& w, const MsgChatS2C& m);
bool DecodeChatS2C(BinaryReader& r, MsgChatS2C& m);
bool DecodeChatHistoryChunk(BinaryReader& r, ChunkHeader& out_chunk, std::vector<MsgChatS2C>& out_msgs);
bool DecodeRoomSnapshot(BinaryReader& r, MsgRoomSnapshot& out);
bool DecodePictureSnapshot(BinaryReader& r, MsgPictureSnapshot& out);
bool DecodePartyUpdate(BinaryReader& r, MsgPartyUpdate& m);
bool EncodePictureShow(BinaryWriter& w, const MsgPictureShow& m, bool include_player_id);
bool DecodePictureShow(BinaryReader& r, MsgPictureShow& m, bool include_player_id);
bool EncodePictureMove(BinaryWriter& w, const MsgPictureMove& m, bool include_player_id);
bool DecodePictureMove(BinaryReader& r, MsgPictureMove& m, bool include_player_id);
bool EncodeCustomEventC2S(BinaryWriter& w, const MsgCustomEvent& m);
bool DecodeCustomEventS2C(BinaryReader& r, MsgCustomEvent& m);
bool DecodeRoomKVUpdate(BinaryReader& r, MsgRoomKVUpdate& m);
bool DecodeRoomKVSync(BinaryReader& r, MsgRoomKVSync& out);
bool EncodeLobbyListReq(BinaryWriter& w, const MsgLobbyListReq& m);
bool DecodeLobbyListChunk(BinaryReader& r, MsgLobbyListChunk& out);
bool EncodeLobbyCreate(BinaryWriter& w, const MsgLobbyCreate& m);
bool EncodeLobbyJoin(BinaryWriter& w, const MsgLobbyJoin& m);
bool DecodeLobbyInfo(BinaryReader& r, MsgLobbyInfo& m);
bool DecodeLobbyStats(BinaryReader& r, MsgLobbyStats& m);
bool DecodeLobbyMembers(BinaryReader& r, MsgLobbyMembers& m);
bool EncodeLobbyUpdateSettings(BinaryWriter& w, const MsgLobbyUpdateSettings& m);
bool EncodeGameModPlayer(BinaryWriter& w, const MsgGameModPlayer& m);
bool EncodeGameBroadcast(BinaryWriter& w, const MsgGameBroadcast& m);
bool EncodeGameQuery(BinaryWriter& w, const MsgGameQuery& m);
bool EncodeRoomMod(BinaryWriter& w, const MsgRoomMod& m);
bool EncodePartyOp(BinaryWriter& w, const MsgPartyOp& m);
bool EncodeBlockOp(BinaryWriter& w, const MsgBlockOp& m);
bool EncodeReportSubmit(BinaryWriter& w, const MsgReportSubmit& m);
bool DecodeReportNotice(BinaryReader& r, MsgReportNotice& m);
bool EncodeAdminCmd(BinaryWriter& w, const MsgAdminCmd& m);

} // namespace Multiplayer

#endif
