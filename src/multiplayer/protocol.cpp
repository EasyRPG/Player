#include "multiplayer/protocol.h"
#include "utils.h"
#include <algorithm>
#include <type_traits>

namespace Multiplayer {

std::string TruncateUtf8Codepoints(std::string_view utf8, size_t max_codepoints) {
	if (max_codepoints == 0 || utf8.empty()) return {};
	if (max_codepoints >= utf8.size()) return std::string(utf8);
	auto r = Utils::UTF8Skip(utf8.data(), utf8.data() + utf8.size(), static_cast<int>(max_codepoints));
	return std::string(utf8.data(), static_cast<size_t>(r.next - utf8.data()));
}

std::string TruncateUtf8Bytes(std::string_view utf8, size_t max_bytes) {
	if (max_bytes == 0 || utf8.empty()) return {};
	std::string out;
	out.reserve(std::min(utf8.size(), max_bytes));
	const char* iter = utf8.data();
	const char* const end = iter + utf8.size();
	while (iter < end) {
		if (*iter == '\0') { ++iter; continue; }
		auto ret = Utils::UTF8Next(iter, end);
		if (ret.next == iter) { ++iter; continue; }
		if (ret.ch == 0 || ret.ch > 0x10FFFFu || (ret.ch >= 0xD800u && ret.ch <= 0xDFFFu)) {
			iter = ret.next;
			continue;
		}
		const size_t step = static_cast<size_t>(ret.next - iter);
		if (step != Utf8CodepointBytes(ret.ch)) {
			iter = ret.next;
			continue;
		}
		if (out.size() + step > max_bytes) break;
		out.append(iter, step);
		iter = ret.next;
	}
	return out;
}

std::string TruncateCommandCodes(std::string_view s, size_t max_bytes) {
	std::string clean = TruncateUtf8Bytes(Utils::TrimWhitespace(s), s.size());
	if (max_bytes == 0 || clean.empty()) return {};
	if (clean.size() <= max_bytes) return clean;
	std::string out;
	size_t start = 0;
	while (start <= clean.size()) {
		size_t comma = clean.find(',', start);
		if (comma == std::string::npos) comma = clean.size();
		std::string_view tok = Utils::TrimWhitespace(std::string_view(clean).substr(start, comma - start));
		if (!tok.empty()) {
			size_t need = tok.size() + (out.empty() ? 0u : 1u);
			if (out.size() + need > max_bytes) break;
			if (!out.empty()) out.push_back(',');
			out.append(tok);
		}
		start = comma + 1;
	}
	return out;
}

bool IsValidUtf8(std::string_view s) {
	const char* p = s.data();
	const char* const end = p + s.size();
	while (p < end) {
		if (*p == '\0') return false;
		auto ret = Utils::UTF8Next(p, end);
		if (ret.ch == 0 || ret.ch > 0x10FFFFu || (ret.ch >= 0xD800u && ret.ch <= 0xDFFFu)) return false;
		const size_t expected = Utf8CodepointBytes(ret.ch);
		if (static_cast<size_t>(ret.next - p) != expected) return false;
		p = ret.next;
	}
	return true;
}

namespace {
template <typename T>
void WriteBE(std::vector<uint8_t>& buf, T v) {
	using U = std::make_unsigned_t<T>;
	const U u = static_cast<U>(v);
	for (size_t i = sizeof(U); i > 0; --i) {
		buf.push_back(static_cast<uint8_t>((u >> ((i - 1) * 8)) & 0xFFu));
	}
}
template <typename T>
bool ReadBE(BinaryReader& r, T& out) {
	using U = std::make_unsigned_t<T>;
	U u = 0;
	for (size_t i = 0; i < sizeof(U); ++i) {
		uint8_t b = 0;
		if (!r.ReadU8(b)) return false;
		u = static_cast<U>((u << 8) | b);
	}
	out = static_cast<T>(u);
	return true;
}
} // namespace

void BinaryWriter::WriteU8(uint8_t v) { buf.push_back(v); }
void BinaryWriter::WriteU16(uint16_t v) { WriteBE(buf, v); }
void BinaryWriter::WriteU32(uint32_t v) { WriteBE(buf, v); }
void BinaryWriter::WriteI16(int16_t v) { WriteBE(buf, v); }
void BinaryWriter::WriteI32(int32_t v) { WriteBE(buf, v); }
void BinaryWriter::WriteI64(int64_t v) { WriteBE(buf, v); }
bool BinaryWriter::WriteStr(std::string_view s) {
	if (s.size() > 65535u || !IsValidUtf8(s)) return false;
	WriteU16(static_cast<uint16_t>(s.size()));
	buf.insert(buf.end(), s.begin(), s.end());
	return true;
}
bool BinaryWriter::WriteBytes(const std::vector<uint8_t>& b) {
	if (b.size() > 65535u) return false;
	WriteU16(static_cast<uint16_t>(b.size()));
	buf.insert(buf.end(), b.begin(), b.end());
	return true;
}

bool BinaryReader::ReadU8(uint8_t& v) {
	if (Remaining() < 1) return false;
	v = ptr[pos++];
	return true;
}
bool BinaryReader::ReadU16(uint16_t& v) { return ReadBE(*this, v); }
bool BinaryReader::ReadU32(uint32_t& v) { return ReadBE(*this, v); }
bool BinaryReader::ReadI16(int16_t& v) { return ReadBE(*this, v); }
bool BinaryReader::ReadI32(int32_t& v) { return ReadBE(*this, v); }
bool BinaryReader::ReadI64(int64_t& v) { return ReadBE(*this, v); }
bool BinaryReader::ReadStr(std::string& s, size_t max_bytes) {
	uint16_t n = 0;
	if (!ReadU16(n) || n > max_bytes || Remaining() < n) return false;
	std::string_view sv(reinterpret_cast<const char*>(ptr + pos), n);
	if (!IsValidUtf8(sv)) return false;
	s.assign(sv);
	pos += n;
	return true;
}
bool BinaryReader::ReadBytes(std::vector<uint8_t>& b, size_t max_bytes) {
	uint16_t n = 0;
	if (!ReadU16(n) || n > max_bytes || Remaining() < n) return false;
	b.assign(ptr + pos, ptr + pos + n);
	pos += n;
	return true;
}

std::vector<uint8_t> BuildFrame(Opcode op, const std::vector<uint8_t>& payload, uint32_t max_payload) {
	const uint32_t cap = (max_payload == 0 || max_payload > HARD_MAX_FRAME_BYTES) ? HARD_MAX_FRAME_BYTES : max_payload;
	if (payload.size() > cap) return {};
	BinaryWriter w;
	w.WriteU32(static_cast<uint32_t>(payload.size()));
	w.WriteU8(static_cast<uint8_t>(op));
	auto out = w.Take();
	out.reserve(out.size() + payload.size());
	out.insert(out.end(), payload.begin(), payload.end());
	return out;
}

bool EncodeCmdPayload(BinaryWriter& w, int32_t code, std::string_view str, const std::vector<int32_t>& params) {
	if (code <= 0 || str.size() > 200 || params.size() > 16) return false;
	w.WriteI32(code);
	if (!w.WriteStr(str)) return false;
	w.WriteU8(static_cast<uint8_t>(params.size()));
	for (int32_t v : params) w.WriteI32(v);
	return true;
}

bool DecodeCmdPayload(const std::vector<uint8_t>& payload, int32_t& out_code, std::string& out_str, std::vector<int32_t>& out_params) {
	BinaryReader r(payload.data(), payload.size());
	uint8_t pcount = 0;
	if (!r.ReadI32(out_code) || !r.ReadStr(out_str, 200) || !r.ReadU8(pcount) || pcount > 16) return false;
	out_params.resize(pcount);
	for (uint8_t i = 0; i < pcount; ++i) {
		if (!r.ReadI32(out_params[i])) return false;
	}
	return r.AtEnd() && out_code > 0;
}

void SanitizeActorVisualState(ActorVisualState& s) {
	s.transparency = std::min<uint8_t>(s.transparency, MAX_TRANSPARENCY);
	s.flags &= 0x07u;
	s.anim_type = std::min<uint8_t>(s.anim_type, MAX_ANIM_TYPE);
	s.move_frequency = Utils::Clamp<uint8_t>(s.move_frequency, MIN_MOVE_FREQUENCY, MAX_MOVE_FREQUENCY);
	s.vehicle_type = std::min<uint8_t>(s.vehicle_type, MAX_VEHICLE_TYPE);
	s.altitude = (s.vehicle_type == 3) ? std::min<uint8_t>(s.altitude, MAX_ALTITUDE) : 0;
	s.layer = std::min<uint8_t>(s.layer, MAX_LAYER);
}

void ClampFlashParams(FlashParams& f) {
	f.r = Utils::Clamp<int32_t>(f.r, MIN_FLASH_VAL, MAX_FLASH_VAL);
	f.g = Utils::Clamp<int32_t>(f.g, MIN_FLASH_VAL, MAX_FLASH_VAL);
	f.b = Utils::Clamp<int32_t>(f.b, MIN_FLASH_VAL, MAX_FLASH_VAL);
	f.power = Utils::Clamp<int32_t>(f.power, MIN_FLASH_VAL, MAX_FLASH_VAL);
	f.frames = std::min<uint16_t>(f.frames, MAX_FLASH_FRAMES);
}

bool ValidatePicTransform(const PicTransform& t) {
	return t.spritesheet_cols >= 1 && t.spritesheet_cols <= MAX_SPRITESHEET_DIM
		&& t.spritesheet_rows >= 1 && t.spritesheet_rows <= MAX_SPRITESHEET_DIM
		&& t.origin <= MAX_ORIGIN;
}

void ClampPicTransform(PicTransform& t) {
	t.position_x = Utils::Clamp<int32_t>(t.position_x, MIN_PIC_POS, MAX_PIC_POS);
	t.position_y = Utils::Clamp<int32_t>(t.position_y, MIN_PIC_POS, MAX_PIC_POS);
	t.map_x = Utils::Clamp<int32_t>(t.map_x, MIN_PIC_MAP_POS, MAX_PIC_MAP_POS);
	t.map_y = Utils::Clamp<int32_t>(t.map_y, MIN_PIC_MAP_POS, MAX_PIC_MAP_POS);
	t.magnify = Utils::Clamp<int32_t>(t.magnify, MIN_PIC_MAGNIFY, MAX_PIC_MAGNIFY);
	t.magnify_height = Utils::Clamp<int32_t>(t.magnify_height, MIN_PIC_MAGNIFY, MAX_PIC_MAGNIFY);
	t.top_trans = Utils::Clamp<int32_t>(t.top_trans, 0, MAX_PIC_TRANS);
	t.bottom_trans = Utils::Clamp<int32_t>(t.bottom_trans, 0, MAX_PIC_TRANS);
	t.red = Utils::Clamp<int32_t>(t.red, 0, MAX_PIC_TONE);
	t.green = Utils::Clamp<int32_t>(t.green, 0, MAX_PIC_TONE);
	t.blue = Utils::Clamp<int32_t>(t.blue, 0, MAX_PIC_TONE);
	t.saturation = Utils::Clamp<int32_t>(t.saturation, 0, MAX_PIC_TONE);
	if (t.effect_mode > MAX_PIC_EFFECT_MODE) t.effect_mode = 0;
	t.effect_power = Utils::Clamp<int32_t>(t.effect_power, MIN_PIC_EFFECT_POWER, MAX_PIC_EFFECT_POWER);
	t.flip_flags &= MAX_PIC_FLIP_FLAGS;
	if (t.blend_mode > MAX_PIC_BLEND_MODE) t.blend_mode = 0;
	if (t.map_layer > MAX_PIC_MAP_LAYER) t.map_layer = MAX_PIC_MAP_LAYER;
	t.pic_flags &= 0x7Fu;
	t.spritesheet_cols = Utils::Clamp<uint16_t>(t.spritesheet_cols, 1, MAX_SPRITESHEET_DIM);
	t.spritesheet_rows = Utils::Clamp<uint16_t>(t.spritesheet_rows, 1, MAX_SPRITESHEET_DIM);
	const uint32_t max_frame = std::min<uint32_t>(
		static_cast<uint32_t>(t.spritesheet_cols) * static_cast<uint32_t>(t.spritesheet_rows) - 1u,
		static_cast<uint32_t>(MAX_SPRITESHEET_FRAME));
	if (t.spritesheet_frame > max_frame) t.spritesheet_frame = static_cast<uint16_t>(max_frame);
	if (t.spritesheet_play_once != 0) t.spritesheet_play_once = 1;
	if (t.origin > MAX_ORIGIN) t.origin = 0;
}

namespace {
struct WriteArchive {
	BinaryWriter& w;
	static constexpr bool is_writing = true;
	bool U8(uint8_t v) { w.WriteU8(v); return true; }
	bool U16(uint16_t v) { w.WriteU16(v); return true; }
	bool U32(uint32_t v) { w.WriteU32(v); return true; }
	bool I16(int16_t v) { w.WriteI16(v); return true; }
	bool I32(int32_t v) { w.WriteI32(v); return true; }
	bool I64(int64_t v) { w.WriteI64(v); return true; }
	bool Bool(bool v) { w.WriteU8(v ? 1 : 0); return true; }
	bool Str(const std::string& s, size_t max_bytes) {
		if (max_bytes > 0 && s.size() > max_bytes) return false;
		return w.WriteStr(s);
	}
	bool Bytes(const std::vector<uint8_t>& b, size_t max_bytes) {
		if (max_bytes > 0 && b.size() > max_bytes) return false;
		return w.WriteBytes(b);
	}
	bool AtEnd() const { return true; }
};

struct ReadArchive {
	BinaryReader& r;
	static constexpr bool is_writing = false;
	bool U8(uint8_t& v) { return r.ReadU8(v); }
	bool U16(uint16_t& v) { return r.ReadU16(v); }
	bool U32(uint32_t& v) { return r.ReadU32(v); }
	bool I16(int16_t& v) { return r.ReadI16(v); }
	bool I32(int32_t& v) { return r.ReadI32(v); }
	bool I64(int64_t& v) { return r.ReadI64(v); }
	bool Bool(bool& v) { uint8_t b = 0; if (!r.ReadU8(b)) return false; v = (b != 0); return true; }
	bool Str(std::string& s, size_t max_bytes) { return r.ReadStr(s, max_bytes); }
	bool Bytes(std::vector<uint8_t>& b, size_t max_bytes) { return r.ReadBytes(b, max_bytes); }
	bool AtEnd() const { return r.AtEnd(); }
};

template <typename Ar, typename Vec, typename Fn>
bool SerializeVec(Ar& ar, Vec& v, size_t max_count, Fn&& elem_fn) {
	if constexpr (Ar::is_writing) {
		if (v.size() > max_count) return false;
		ar.U16(static_cast<uint16_t>(v.size()));
		for (const auto& item : v) if (!elem_fn(item)) return false;
		return true;
	} else {
		uint16_t count = 0;
		if (!ar.U16(count) || count > max_count) return false;
		v.resize(count);
		for (uint16_t i = 0; i < count; ++i) if (!elem_fn(v[i])) return false;
		return true;
	}
}

template <typename Ar, typename Vec>
bool SerializeStrVec(Ar& ar, Vec& v, size_t max_count = MAX_CSV_VEC_ENTRIES, size_t max_item = MAX_CSV_VEC_ITEM_BYTES) {
	return SerializeVec(ar, v, max_count, [&](auto& s) { return ar.Str(s, max_item); });
}

template <typename Ar, typename H>
bool SerializeChunkHeader(Ar& ar, H& h) {
	if (!(ar.U32(h.stream_id) && ar.U16(h.chunk_index) && ar.U16(h.chunk_total))) return false;
	return h.chunk_total > 0 && h.chunk_index < h.chunk_total;
}

template <typename Ar, typename S>
bool SerializeActorVisualState(Ar& ar, S& s) {
	if constexpr (Ar::is_writing) {
		ActorVisualState c = s;
		SanitizeActorVisualState(c);
		return ar.U8(c.transparency) && ar.U8(c.flags) && ar.U8(c.anim_type)
			&& ar.U8(c.move_frequency) && ar.U8(c.vehicle_type)
			&& ar.U8(c.altitude) && ar.U8(c.layer);
	} else {
		if (!(ar.U8(s.transparency) && ar.U8(s.flags) && ar.U8(s.anim_type)
			&& ar.U8(s.move_frequency) && ar.U8(s.vehicle_type)
			&& ar.U8(s.altitude) && ar.U8(s.layer))) return false;
		SanitizeActorVisualState(s);
		return true;
	}
}

template <typename Ar, typename F>
bool SerializeFlashParams(Ar& ar, F& f) {
	if constexpr (Ar::is_writing) {
		FlashParams c = f;
		ClampFlashParams(c);
		return ar.I32(c.r) && ar.I32(c.g) && ar.I32(c.b) && ar.I32(c.power) && ar.U16(c.frames);
	} else {
		if (!(ar.I32(f.r) && ar.I32(f.g) && ar.I32(f.b) && ar.I32(f.power) && ar.U16(f.frames))) return false;
		if (f.frames > MAX_FLASH_FRAMES) return false;
		ClampFlashParams(f);
		return true;
	}
}

template <typename Ar, typename T>
bool SerializePicTransform(Ar& ar, T& t) {
	if constexpr (Ar::is_writing) {
		if (!ValidatePicTransform(t)) return false;
		PicTransform c = t;
		ClampPicTransform(c);
		return ar.I32(c.position_x) && ar.I32(c.position_y)
			&& ar.I32(c.map_x) && ar.I32(c.map_y)
			&& ar.I32(c.magnify) && ar.I32(c.magnify_height)
			&& ar.I32(c.top_trans) && ar.I32(c.bottom_trans)
			&& ar.I32(c.red) && ar.I32(c.green) && ar.I32(c.blue) && ar.I32(c.saturation)
			&& ar.U8(c.effect_mode) && ar.I32(c.effect_power)
			&& ar.U8(c.flip_flags) && ar.U8(c.blend_mode)
			&& ar.U8(c.map_layer) && ar.U8(c.pic_flags)
			&& ar.U16(c.spritesheet_cols) && ar.U16(c.spritesheet_rows)
			&& ar.U16(c.spritesheet_frame) && ar.U8(c.spritesheet_speed)
			&& ar.U8(c.spritesheet_play_once) && ar.U8(c.origin);
	} else {
		const bool ok = ar.I32(t.position_x) && ar.I32(t.position_y)
			&& ar.I32(t.map_x) && ar.I32(t.map_y)
			&& ar.I32(t.magnify) && ar.I32(t.magnify_height)
			&& ar.I32(t.top_trans) && ar.I32(t.bottom_trans)
			&& ar.I32(t.red) && ar.I32(t.green) && ar.I32(t.blue) && ar.I32(t.saturation)
			&& ar.U8(t.effect_mode) && ar.I32(t.effect_power)
			&& ar.U8(t.flip_flags) && ar.U8(t.blend_mode)
			&& ar.U8(t.map_layer) && ar.U8(t.pic_flags)
			&& ar.U16(t.spritesheet_cols) && ar.U16(t.spritesheet_rows)
			&& ar.U16(t.spritesheet_frame) && ar.U8(t.spritesheet_speed)
			&& ar.U8(t.spritesheet_play_once) && ar.U8(t.origin);
		if (!ok || !ValidatePicTransform(t)) return false;
		ClampPicTransform(t);
		return true;
	}
}

template <typename Ar, typename FP>
bool SerializeGameFingerprint(Ar& ar, FP& fp) {
	return ar.Str(fp.game_name, 128) && ar.Str(fp.engine_version, 32) && ar.Str(fp.db_hash, 64);
}

template <typename Ar, typename P>
bool SerializeRoomPolicy(Ar& ar, P& p) {
	if constexpr (Ar::is_writing) {
		uint16_t pic_lim = p.picture_limit == 0 ? 1000 : p.picture_limit;
		uint16_t se_r = std::max<uint16_t>(1, p.se_rate_per_sec);
		uint16_t cu_r = std::max<uint16_t>(1, p.custom_rate_per_sec);
		uint16_t ch_r = std::max<uint16_t>(1, p.chat_rate_per_sec);
		uint16_t nm_b = std::min<uint16_t>(MAX_DISPLAY_NAME_BYTES, std::max<uint16_t>(1, p.name_max_bytes));
		std::string b_ids = TruncateCommandCodes(p.battle_anim_ids, 512);
		std::string pcmd = TruncateCommandCodes(p.player_command_codes, 512);
		std::string spm = TruncateCommandCodes(p.sp_maps, 512);
		return ar.Bool(p.allow_pictures) && ar.U16(p.max_pictures_per_player) && ar.U16(pic_lim)
			&& ar.Str(p.pictures, MAX_RULE_STRING_BYTES) && ar.Str(p.picture_ids_rules, MAX_PICTURE_IDS_BYTES)
			&& ar.Bool(p.allow_se) && ar.U16(se_r) && ar.Str(p.sounds, MAX_RULE_STRING_BYTES)
			&& ar.Bool(p.allow_battle_anims) && ar.Str(b_ids, 512)
			&& ar.Bool(p.allow_custom_events) && ar.Bool(p.allow_global_custom_events)
			&& ar.Str(p.custom_channels, MAX_RULE_STRING_BYTES)
			&& ar.U32(p.custom_max_payload_bytes) && ar.U16(cu_r)
			&& ar.Bool(p.allow_room_kv) && ar.Str(p.room_kv_namespaces, MAX_RULE_STRING_BYTES)
			&& ar.U16(p.room_kv_max_keys) && ar.U32(p.room_kv_max_value_bytes)
			&& ar.Bool(p.allow_global_chat) && ar.U16(p.chat_max_bytes) && ar.U16(ch_r) && ar.U16(p.global_chat_cooldown_sec)
			&& ar.U16(nm_b) && ar.Str(pcmd, 512) && ar.Str(spm, 512)
			&& ar.Bool(p.announce_joins) && ar.Bool(p.announce_leaves)
			&& ar.Str(p.join_message_fmt, 256) && ar.Str(p.leave_message_fmt, 256)
			&& ar.U16(p.kick_rejoin_cooldown_sec)
			&& SerializeStrVec(ar, p.reserved_names)
			&& SerializeStrVec(ar, p.word_filter, MAX_FILTER_PATTERNS, MAX_FILTER_PATTERN_BYTES)
			&& SerializeStrVec(ar, p.name_filter, MAX_FILTER_PATTERNS, MAX_FILTER_PATTERN_BYTES);
	} else {
		if (!(ar.Bool(p.allow_pictures) && ar.U16(p.max_pictures_per_player) && ar.U16(p.picture_limit)
			&& ar.Str(p.pictures, MAX_RULE_STRING_BYTES) && ar.Str(p.picture_ids_rules, MAX_PICTURE_IDS_BYTES)
			&& ar.Bool(p.allow_se) && ar.U16(p.se_rate_per_sec) && p.se_rate_per_sec > 0
			&& ar.Str(p.sounds, MAX_RULE_STRING_BYTES)
			&& ar.Bool(p.allow_battle_anims) && ar.Str(p.battle_anim_ids, 512)
			&& ar.Bool(p.allow_custom_events) && ar.Bool(p.allow_global_custom_events)
			&& ar.Str(p.custom_channels, MAX_RULE_STRING_BYTES)
			&& ar.U32(p.custom_max_payload_bytes) && ar.U16(p.custom_rate_per_sec) && p.custom_rate_per_sec > 0
			&& ar.Bool(p.allow_room_kv) && ar.Str(p.room_kv_namespaces, MAX_RULE_STRING_BYTES)
			&& ar.U16(p.room_kv_max_keys) && ar.U32(p.room_kv_max_value_bytes)
			&& ar.Bool(p.allow_global_chat) && ar.U16(p.chat_max_bytes) && ar.U16(p.chat_rate_per_sec) && p.chat_rate_per_sec > 0
			&& ar.U16(p.global_chat_cooldown_sec)
			&& ar.U16(p.name_max_bytes) && ar.Str(p.player_command_codes, 512) && ar.Str(p.sp_maps, 512)
			&& ar.Bool(p.announce_joins) && ar.Bool(p.announce_leaves)
			&& ar.Str(p.join_message_fmt, 256) && ar.Str(p.leave_message_fmt, 256)
			&& ar.U16(p.kick_rejoin_cooldown_sec)
			&& SerializeStrVec(ar, p.reserved_names)
			&& SerializeStrVec(ar, p.word_filter, MAX_FILTER_PATTERNS, MAX_FILTER_PATTERN_BYTES)
			&& SerializeStrVec(ar, p.name_filter, MAX_FILTER_PATTERNS, MAX_FILTER_PATTERN_BYTES))) {
			return false;
		}
		if (p.picture_limit == 0) p.picture_limit = 1000;
		return true;
	}
}

template <typename Ar, typename PR>
bool SerializeRoomPreset(Ar& ar, PR& pr) {
	return ar.Str(pr.id, 32) && ar.Str(pr.label, 64) && SerializeRoomPolicy(ar, pr.policy);
}

template <typename Ar, typename L>
bool SerializeRelayLimits(Ar& ar, L& l) {
	if constexpr (Ar::is_writing) {
		uint16_t pic_lim = l.picture_limit == 0 ? 1000 : l.picture_limit;
		uint16_t se_r = std::max<uint16_t>(1, l.se_rate_per_sec);
		uint16_t cu_r = std::max<uint16_t>(1, l.custom_rate_per_sec);
		uint16_t ch_r = std::max<uint16_t>(1, l.chat_rate_per_sec);
		uint16_t nm_b = std::min<uint16_t>(MAX_DISPLAY_NAME_BYTES, std::max<uint16_t>(1, l.name_max_bytes));
		uint16_t rp_m = std::max<uint16_t>(1, l.report_rate_per_min);
		std::string b_ids = TruncateCommandCodes(l.battle_anim_ids, 512);
		std::string pcmd = TruncateCommandCodes(l.player_command_codes, 512);
		std::string ocmd = TruncateCommandCodes(l.oper_command_codes, 512);
		std::string spm = TruncateCommandCodes(l.sp_maps, 512);
		return ar.Bool(l.allow_pictures) && ar.U16(l.max_pictures_per_player) && ar.U16(pic_lim)
			&& ar.Str(l.pictures, MAX_RULE_STRING_BYTES) && ar.Str(l.picture_ids_rules, MAX_PICTURE_IDS_BYTES)
			&& ar.Bool(l.allow_se) && ar.U16(se_r) && ar.Str(l.sounds, MAX_RULE_STRING_BYTES)
			&& ar.Bool(l.allow_battle_anims) && ar.Str(b_ids, 512)
			&& ar.Bool(l.allow_custom_events) && ar.Bool(l.allow_global_custom_events)
			&& ar.Str(l.custom_channels, MAX_RULE_STRING_BYTES)
			&& ar.U32(l.custom_max_payload_bytes) && ar.U16(cu_r)
			&& ar.Bool(l.allow_room_kv) && ar.Str(l.room_kv_namespaces, MAX_RULE_STRING_BYTES)
			&& ar.U16(l.room_kv_max_keys) && ar.U32(l.room_kv_max_value_bytes) && ar.U32(l.max_kv_bytes_per_lobby)
			&& ar.Bool(l.allow_global_chat) && ar.U16(l.chat_max_bytes) && ar.U16(ch_r) && ar.U16(l.global_chat_cooldown_sec)
			&& ar.U16(nm_b) && ar.U16(l.max_lobby_players) && ar.U16(l.max_parties_per_lobby)
			&& ar.U16(l.max_party_members) && ar.U16(l.max_lobbies_per_ip)
			&& ar.U16(l.reconnect_grace_sec) && ar.U16(l.host_grace_sec)
			&& ar.U16(l.idle_room_ttl_sec) && ar.U16(l.idle_lobby_ttl_sec)
			&& ar.U16(rp_m) && ar.Bool(l.allow_color_tags_in_server_msg)
			&& ar.Str(l.default_room_preset, 32)
			&& ar.Str(pcmd, 512) && ar.Str(ocmd, 512) && ar.Str(l.channel_command_codes, 512)
			&& ar.Str(l.oper_only_channels, MAX_RULE_STRING_BYTES)
			&& ar.Str(spm, 512)
			&& SerializeVec(ar, l.presets, MAX_ROOM_PRESETS, [&](auto& pr) { return SerializeRoomPreset(ar, pr); });
	} else {
		if (!(ar.Bool(l.allow_pictures) && ar.U16(l.max_pictures_per_player) && ar.U16(l.picture_limit)
			&& ar.Str(l.pictures, MAX_RULE_STRING_BYTES) && ar.Str(l.picture_ids_rules, MAX_PICTURE_IDS_BYTES)
			&& ar.Bool(l.allow_se) && ar.U16(l.se_rate_per_sec) && l.se_rate_per_sec > 0
			&& ar.Str(l.sounds, MAX_RULE_STRING_BYTES)
			&& ar.Bool(l.allow_battle_anims) && ar.Str(l.battle_anim_ids, 512)
			&& ar.Bool(l.allow_custom_events) && ar.Bool(l.allow_global_custom_events)
			&& ar.Str(l.custom_channels, MAX_RULE_STRING_BYTES)
			&& ar.U32(l.custom_max_payload_bytes) && ar.U16(l.custom_rate_per_sec) && l.custom_rate_per_sec > 0
			&& ar.Bool(l.allow_room_kv) && ar.Str(l.room_kv_namespaces, MAX_RULE_STRING_BYTES)
			&& ar.U16(l.room_kv_max_keys) && ar.U32(l.room_kv_max_value_bytes) && ar.U32(l.max_kv_bytes_per_lobby)
			&& ar.Bool(l.allow_global_chat) && ar.U16(l.chat_max_bytes) && ar.U16(l.chat_rate_per_sec) && l.chat_rate_per_sec > 0
			&& ar.U16(l.global_chat_cooldown_sec)
			&& ar.U16(l.name_max_bytes) && ar.U16(l.max_lobby_players) && ar.U16(l.max_parties_per_lobby)
			&& ar.U16(l.max_party_members) && ar.U16(l.max_lobbies_per_ip)
			&& ar.U16(l.reconnect_grace_sec) && ar.U16(l.host_grace_sec)
			&& ar.U16(l.idle_room_ttl_sec) && ar.U16(l.idle_lobby_ttl_sec)
			&& ar.U16(l.report_rate_per_min) && l.report_rate_per_min > 0
			&& ar.Bool(l.allow_color_tags_in_server_msg)
			&& ar.Str(l.default_room_preset, 32)
			&& ar.Str(l.player_command_codes, 512) && ar.Str(l.oper_command_codes, 512)
			&& ar.Str(l.channel_command_codes, 512)
			&& ar.Str(l.oper_only_channels, MAX_RULE_STRING_BYTES)
			&& ar.Str(l.sp_maps, 512)
			&& SerializeVec(ar, l.presets, MAX_ROOM_PRESETS, [&](auto& pr) { return SerializeRoomPreset(ar, pr); }))) {
			return false;
		}
		if (l.picture_limit == 0) l.picture_limit = 1000;
		return true;
	}
}

template <typename Ar, typename M>
bool SerializeHello(Ar& ar, M& m) {
	return ar.U16(m.protocol_version) && ar.U32(m.protocol_features)
		&& ar.Str(m.password, 256) && ar.Str(m.display_name, MAX_DISPLAY_NAME_BYTES)
		&& ar.U32(m.client_caps) && ar.Str(m.reconnect_token, 64) && ar.Str(m.host_token, 64);
}

template <typename Ar, typename M>
bool SerializeServerInfo(Ar& ar, M& m) {
	return ar.U16(m.protocol_version) && ar.U32(m.protocol_features) && ar.U32(m.server_features)
		&& ar.U8(m.server_mode) && ar.U8(m.requires_password)
		&& ar.Str(m.server_name, 128) && ar.Str(m.banner, 512)
		&& ar.U32(m.online_players) && ar.U32(m.max_clients) && ar.U16(m.public_games)
		&& ar.Str(m.public_url, 256) && ar.Str(m.gm_url, 256) && ar.Str(m.terms_url, 256);
}

template <typename Ar, typename M>
bool SerializeWelcome(Ar& ar, M& m) {
	return ar.U32(m.player_id) && ar.U32(m.protocol_features)
		&& ar.U32(m.heartbeat_ms) && ar.U32(m.read_timeout_ms) && ar.U32(m.max_frame_bytes)
		&& ar.Str(m.reconnect_token, 64) && ar.U32(m.rebound_lobby_id)
		&& SerializeRelayLimits(ar, m.limits) && SerializeRoomPolicy(ar, m.policy)
		&& ar.Str(m.server_name, 128) && ar.U8(m.allow_server_color_tags) && ar.U8(m.server_mode);
}

template <typename Ar, typename M>
bool SerializeReject(Ar& ar, M& m) {
	return ar.U8(m.reason_code) && ar.U8(m.reconnect_allowed) && ar.Str(m.message, 1024);
}

template <typename Ar, typename M>
bool SerializeError(Ar& ar, M& m) {
	uint16_t code = static_cast<uint16_t>(m.code);
	const bool ok = ar.U32(m.request_id) && ar.U8(m.op_context) && ar.U16(code) && ar.U32(m.retry_after_sec) && ar.Str(m.message, 512);
	if constexpr (!Ar::is_writing) { if (ok) m.code = static_cast<ErrCode>(code); }
	return ok;
}

template <typename Ar, typename M>
bool SerializeRPCResult(Ar& ar, M& m) {
	return ar.U32(m.request_id) && ar.U8(m.op_context) && SerializeChunkHeader(ar, m.chunk) && ar.Bytes(m.payload, HARD_MAX_FRAME_BYTES);
}

template <typename Ar, typename M>
bool SerializeRoomJoin(Ar& ar, M& m) {
	return ar.U32(m.request_id) && ar.I32(m.room_id) && ar.I32(m.pos_x) && ar.I32(m.pos_y)
		&& ar.U8(m.facing) && ar.U8(m.speed) && SerializeActorVisualState(ar, m.visual_state)
		&& ar.Str(m.sprite_name, MAX_SPRITE_NAME_BYTES) && ar.I16(m.sprite_index)
		&& ar.Str(m.system_graphic, MAX_SYSTEM_NAME_BYTES);
}

template <typename Ar, typename M>
bool SerializeRoomEnter(Ar& ar, M& m) {
	return ar.I32(m.room_id) && ar.U8(m.moderated) && ar.U32(m.total_online_players) && ar.U32(m.game_online_players);
}

template <typename Ar, typename M>
bool SerializePlayerJoin(Ar& ar, M& m) {
	uint8_t has_rf = m.has_repeating_flash ? 1 : 0;
	const bool ok = ar.U32(m.player_id) && ar.Str(m.name, MAX_DISPLAY_NAME_BYTES) && ar.I32(m.pos_x) && ar.I32(m.pos_y)
		&& ar.U8(m.facing) && ar.U8(m.speed) && SerializeActorVisualState(ar, m.visual_state)
		&& ar.Str(m.sprite_name, MAX_SPRITE_NAME_BYTES) && ar.I16(m.sprite_index)
		&& ar.Str(m.system_graphic, MAX_SYSTEM_NAME_BYTES) && ar.U8(has_rf);
	if (!ok) return false;
	if constexpr (!Ar::is_writing) m.has_repeating_flash = has_rf;
	return !has_rf || SerializeFlashParams(ar, m.repeating_flash);
}

template <typename Ar, typename M>
bool SerializeChatS2CFields(Ar& ar, M& m) {
	return ar.U32(m.sender_id) && ar.U8(m.sender_role) && ar.U8(m.type) && ar.U8(m.channel) && ar.I32(m.room_id)
		&& ar.Str(m.sender_name, MAX_DISPLAY_NAME_BYTES) && ar.Str(m.text, 4096)
		&& ar.U32(m.msg_id) && ar.I64(m.timestamp);
}

template <typename Ar, typename M>
bool SerializePictureShow(Ar& ar, M& m, bool include_player_id) {
	if constexpr (Ar::is_writing) { if (m.pic_id == 0) return false; }
	return (!include_player_id || ar.U32(m.player_id)) && ar.U16(m.pic_id) && m.pic_id >= 1
		&& SerializePicTransform(ar, m.transform) && ar.Str(m.name, MAX_PIC_NAME_BYTES)
		&& ar.U8(m.use_transparent_color) && ar.U8(m.fixed_to_map)
		&& ar.I32(m.rotation_milli) && ar.I32(m.waver);
}

template <typename Ar, typename M>
bool SerializePictureMove(Ar& ar, M& m, bool include_player_id) {
	if constexpr (Ar::is_writing) { if (m.pic_id == 0) return false; }
	return (!include_player_id || ar.U32(m.player_id)) && ar.U16(m.pic_id) && m.pic_id >= 1
		&& SerializePicTransform(ar, m.transform) && ar.I16(m.duration);
}

template <typename Fn>
bool WriteMsg(BinaryWriter& w, Fn&& fn) { WriteArchive ar{w}; return fn(ar); }
template <typename Fn>
bool ReadMsg(BinaryReader& r, Fn&& fn) { ReadArchive ar{r}; return fn(ar) && ar.AtEnd(); }
} // namespace

void EncodeActorVisualState(BinaryWriter& w, const ActorVisualState& s) { WriteMsg(w, [&](auto& ar) { return SerializeActorVisualState(ar, s); }); }
bool DecodeActorVisualState(BinaryReader& r, ActorVisualState& s) { ReadArchive ar{r}; return SerializeActorVisualState(ar, s); }
void EncodeFlashParams(BinaryWriter& w, const FlashParams& f) { WriteMsg(w, [&](auto& ar) { return SerializeFlashParams(ar, f); }); }
bool DecodeFlashParams(BinaryReader& r, FlashParams& f) { ReadArchive ar{r}; return SerializeFlashParams(ar, f); }
bool EncodeChunkHeader(BinaryWriter& w, const ChunkHeader& h) { return WriteMsg(w, [&](auto& ar) { return SerializeChunkHeader(ar, h); }); }
bool DecodeChunkHeader(BinaryReader& r, ChunkHeader& h) { ReadArchive ar{r}; return SerializeChunkHeader(ar, h); }
bool EncodeGameFingerprint(BinaryWriter& w, const GameFingerprint& fp) { return WriteMsg(w, [&](auto& ar) { return SerializeGameFingerprint(ar, fp); }); }
bool DecodeGameFingerprint(BinaryReader& r, GameFingerprint& fp) { ReadArchive ar{r}; return SerializeGameFingerprint(ar, fp); }
bool EncodeRelayLimits(BinaryWriter& w, const RelayLimits& l) { return WriteMsg(w, [&](auto& ar) { return SerializeRelayLimits(ar, l); }); }
bool DecodeRelayLimits(BinaryReader& r, RelayLimits& l) { ReadArchive ar{r}; return SerializeRelayLimits(ar, l); }
bool EncodeRoomPolicy(BinaryWriter& w, const RoomPolicy& p) { return WriteMsg(w, [&](auto& ar) { return SerializeRoomPolicy(ar, p); }); }
bool DecodeRoomPolicy(BinaryReader& r, RoomPolicy& p) { ReadArchive ar{r}; return SerializeRoomPolicy(ar, p); }

bool EncodeHello(BinaryWriter& w, const MsgHello& m) { return WriteMsg(w, [&](auto& a) { return SerializeHello(a, m); }); }
bool DecodeHello(BinaryReader& r, MsgHello& m) { return ReadMsg(r, [&](auto& a) { return SerializeHello(a, m); }); }
bool EncodeServerInfo(BinaryWriter& w, const MsgServerInfo& m) { return WriteMsg(w, [&](auto& a) { return SerializeServerInfo(a, m); }); }
bool DecodeServerInfo(BinaryReader& r, MsgServerInfo& m) { return ReadMsg(r, [&](auto& a) { return SerializeServerInfo(a, m); }); }
bool EncodeWelcome(BinaryWriter& w, const MsgWelcome& m) { return WriteMsg(w, [&](auto& a) { return SerializeWelcome(a, m); }); }
bool DecodeWelcome(BinaryReader& r, MsgWelcome& m) { return ReadMsg(r, [&](auto& a) { return SerializeWelcome(a, m); }); }
bool EncodeReject(BinaryWriter& w, const MsgReject& m) { return WriteMsg(w, [&](auto& a) { return SerializeReject(a, m); }); }
bool DecodeReject(BinaryReader& r, MsgReject& m) { return ReadMsg(r, [&](auto& a) { return SerializeReject(a, m); }); }
bool EncodeError(BinaryWriter& w, const MsgError& m) { return WriteMsg(w, [&](auto& a) { return SerializeError(a, m); }); }
bool DecodeError(BinaryReader& r, MsgError& m) { return ReadMsg(r, [&](auto& a) { return SerializeError(a, m); }); }
bool EncodeRPCResult(BinaryWriter& w, const MsgRPCResult& m) { return WriteMsg(w, [&](auto& a) { return SerializeRPCResult(a, m); }); }
bool DecodeRPCResult(BinaryReader& r, MsgRPCResult& m) { return ReadMsg(r, [&](auto& a) { return SerializeRPCResult(a, m); }); }
bool EncodeRoomJoin(BinaryWriter& w, const MsgRoomJoin& m) { return WriteMsg(w, [&](auto& a) { return SerializeRoomJoin(a, m); }); }
bool DecodeRoomJoin(BinaryReader& r, MsgRoomJoin& m) { return ReadMsg(r, [&](auto& a) { return SerializeRoomJoin(a, m); }); }
void EncodeRoomEnter(BinaryWriter& w, const MsgRoomEnter& m) { WriteMsg(w, [&](auto& a) { return SerializeRoomEnter(a, m); }); }
bool DecodeRoomEnter(BinaryReader& r, MsgRoomEnter& m) { return ReadMsg(r, [&](auto& a) { return SerializeRoomEnter(a, m); }); }
bool EncodePlayerJoin(BinaryWriter& w, const MsgPlayerJoin& m) { return WriteMsg(w, [&](auto& a) { return SerializePlayerJoin(a, m); }); }
bool DecodePlayerJoin(BinaryReader& r, MsgPlayerJoin& m) { return ReadMsg(r, [&](auto& a) { return SerializePlayerJoin(a, m); }); }
bool EncodeChatS2C(BinaryWriter& w, const MsgChatS2C& m) { return WriteMsg(w, [&](auto& a) { return SerializeChatS2CFields(a, m); }); }
bool DecodeChatS2C(BinaryReader& r, MsgChatS2C& m) { return ReadMsg(r, [&](auto& a) { return SerializeChatS2CFields(a, m); }); }
bool EncodePictureShow(BinaryWriter& w, const MsgPictureShow& m, bool include_player_id) { return WriteMsg(w, [&](auto& a) { return SerializePictureShow(a, m, include_player_id); }); }
bool DecodePictureShow(BinaryReader& r, MsgPictureShow& m, bool include_player_id) { return ReadMsg(r, [&](auto& a) { return SerializePictureShow(a, m, include_player_id); }); }
bool EncodePictureMove(BinaryWriter& w, const MsgPictureMove& m, bool include_player_id) { return WriteMsg(w, [&](auto& a) { return SerializePictureMove(a, m, include_player_id); }); }
bool DecodePictureMove(BinaryReader& r, MsgPictureMove& m, bool include_player_id) { return ReadMsg(r, [&](auto& a) { return SerializePictureMove(a, m, include_player_id); }); }

bool DecodeChatHistoryChunk(BinaryReader& r, ChunkHeader& out_chunk, std::vector<MsgChatS2C>& out_msgs) {
	ReadArchive ar{r};
	return SerializeChunkHeader(ar, out_chunk)
		&& SerializeVec(ar, out_msgs, 256u, [&](auto& m) { return SerializeChatS2CFields(ar, m); })
		&& ar.AtEnd();
}

bool DecodeRoomSnapshot(BinaryReader& r, MsgRoomSnapshot& out) {
	ReadArchive ar{r};
	return ar.I32(out.room_id) && SerializeChunkHeader(ar, out.chunk)
		&& SerializeVec(ar, out.peers, 256u, [&](auto& p) { return SerializePlayerJoin(ar, p); })
		&& ar.AtEnd();
}

bool DecodePictureSnapshot(BinaryReader& r, MsgPictureSnapshot& out) {
	ReadArchive ar{r};
	return ar.I32(out.room_id) && SerializeChunkHeader(ar, out.chunk)
		&& SerializeVec(ar, out.pics, 512u, [&](auto& ps) { return SerializePictureShow(ar, ps, true); })
		&& ar.AtEnd();
}

bool DecodePartyUpdate(BinaryReader& r, MsgPartyUpdate& m) {
	ReadArchive ar{r};
	return SerializeChunkHeader(ar, m.chunk)
		&& ar.U32(m.party_id) && ar.Str(m.name, 128) && ar.U8(m.is_public)
		&& ar.Str(m.description, 512) && ar.U32(m.owner_id)
		&& SerializeVec(ar, m.members, MAX_PARTY_MEMBERS, [&](auto& mem) {
			return ar.U32(mem.player_id) && ar.Str(mem.name, MAX_DISPLAY_NAME_BYTES) && ar.I32(mem.room_id);
		}) && ar.AtEnd();
}

bool EncodeCustomEventC2S(BinaryWriter& w, const MsgCustomEvent& m) {
	const uint32_t cap = CustomEventPayloadLimit(HARD_MAX_FRAME_BYTES, m.channel);
	if (m.payload.size() > cap) return false;
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.U8(m.audience) && ar.U32(m.target_id) && ar.Str(m.channel, 256) && ar.Bytes(m.payload, cap);
}

bool DecodeCustomEventS2C(BinaryReader& r, MsgCustomEvent& m) {
	ReadArchive ar{r};
	if (!(ar.U32(m.sender_id) && ar.U8(m.audience) && ar.I32(m.room_id) && ar.Str(m.channel, 256))) return false;
	const uint32_t cap = CustomEventPayloadLimit(HARD_MAX_FRAME_BYTES, m.channel);
	return ar.Bytes(m.payload, cap) && ar.AtEnd();
}

bool DecodeRoomKVUpdate(BinaryReader& r, MsgRoomKVUpdate& m) {
	ReadArchive ar{r};
	if (!(ar.U32(m.sender_id) && ar.U8(m.op) && ar.Str(m.ns, 128) && ar.Str(m.key, 256))) return false;
	const uint32_t cap = RoomKVValueLimit(HARD_MAX_FRAME_BYTES, m.ns, m.key);
	return ar.Bytes(m.value, cap) && ar.AtEnd();
}

bool DecodeRoomKVSync(BinaryReader& r, MsgRoomKVSync& out) {
	ReadArchive ar{r};
	return ar.I32(out.room_id) && SerializeChunkHeader(ar, out.chunk)
		&& SerializeVec(ar, out.entries, 512u, [&](auto& e) {
			if (!(ar.Str(e.ns, 128) && ar.Str(e.key, 256))) return false;
			return ar.Bytes(e.value, RoomKVValueLimit(HARD_MAX_FRAME_BYTES, e.ns, e.key));
		}) && ar.AtEnd();
}

bool EncodeLobbyListReq(BinaryWriter& w, const MsgLobbyListReq& m) {
	WriteArchive ar{w};
	if (!(ar.U32(m.request_id) && ar.U16(m.offset) && ar.U16(m.limit) && ar.Str(m.search, 64) && ar.Bool(m.filter_by_fingerprint))) return false;
	return !m.filter_by_fingerprint || SerializeGameFingerprint(ar, m.fingerprint);
}

bool DecodeLobbyListChunk(BinaryReader& r, MsgLobbyListChunk& out) {
	ReadArchive ar{r};
	return ar.U32(out.request_id) && SerializeChunkHeader(ar, out.chunk) && ar.U16(out.total_count)
		&& SerializeVec(ar, out.entries, MAX_LOBBY_LIST_ENTRIES, [&](auto& e) {
			return ar.U32(e.lobby_id) && ar.Str(e.code, 32) && ar.Str(e.name, 128)
				&& SerializeGameFingerprint(ar, e.fingerprint)
				&& ar.U8(e.is_public) && ar.U8(e.has_password)
				&& ar.U16(e.player_count) && ar.U16(e.max_players);
		}) && ar.AtEnd();
}

bool EncodeLobbyCreate(BinaryWriter& w, const MsgLobbyCreate& m) {
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.Str(m.name, 128) && SerializeGameFingerprint(ar, m.fingerprint)
		&& ar.Str(m.password, 64) && ar.U8(m.is_public) && ar.U8(m.share_code)
		&& ar.U16(m.max_players) && ar.Str(m.preset, 32) && ar.Str(m.topic, 512)
		&& SerializeRoomPolicy(ar, m.policy);
}

bool EncodeLobbyJoin(BinaryWriter& w, const MsgLobbyJoin& m) {
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.Str(m.target, 128) && ar.Str(m.password, 64) && ar.Str(m.host_token, 64);
}

bool DecodeLobbyInfo(BinaryReader& r, MsgLobbyInfo& m) {
	ReadArchive ar{r};
	return ar.U32(m.lobby_id) && ar.Str(m.code, 32) && ar.Str(m.name, 128)
		&& SerializeGameFingerprint(ar, m.fingerprint)
		&& ar.U8(m.is_public) && ar.U8(m.has_password) && ar.U8(m.share_code)
		&& ar.U16(m.max_players) && ar.Str(m.preset, 32)
		&& SerializeRoomPolicy(ar, m.requested) && SerializeRoomPolicy(ar, m.effective)
		&& SerializeStrVec(ar, m.clamped_fields, MAX_CSV_VEC_ENTRIES, 64)
		&& ar.Str(m.topic, 512)
		&& SerializeVec(ar, m.cohost_ids, 64u, [&](auto& id) { return ar.U32(id); })
		&& ar.AtEnd();
}

bool DecodeLobbyStats(BinaryReader& r, MsgLobbyStats& m) {
	ReadArchive ar{r};
	return ar.U32(m.lobby_id) && ar.U16(m.player_count) && ar.U32(m.owner_id) && ar.U8(m.host_connected) && ar.AtEnd();
}

bool DecodeLobbyMembers(BinaryReader& r, MsgLobbyMembers& m) {
	ReadArchive ar{r};
	return ar.U32(m.lobby_id) && ar.U8(m.mode) && SerializeChunkHeader(ar, m.chunk)
		&& SerializeVec(ar, m.entries, 512u, [&](auto& e) {
			return ar.U8(e.op) && ar.U32(e.player_id) && ar.Str(e.name, MAX_DISPLAY_NAME_BYTES)
				&& ar.U8(e.role) && ar.U8(e.muted) && ar.U8(e.is_oper) && ar.I32(e.room_id);
		}) && ar.AtEnd();
}

bool EncodeLobbyUpdateSettings(BinaryWriter& w, const MsgLobbyUpdateSettings& m) {
	WriteArchive ar{w};
	if (!(ar.U32(m.request_id) && ar.U16(m.field_mask))) return false;
	if ((m.field_mask & SET_MASK_NAME) && !ar.Str(m.name, 128)) return false;
	if ((m.field_mask & SET_MASK_GAME_NAME) && !ar.Str(m.game_name, 128)) return false;
	if ((m.field_mask & SET_MASK_TOPIC) && !ar.Str(m.topic, 512)) return false;
	if ((m.field_mask & SET_MASK_IS_PUBLIC) && !ar.U8(m.is_public)) return false;
	if ((m.field_mask & SET_MASK_PASSWORD) && !ar.Str(m.password, 64)) return false;
	if ((m.field_mask & SET_MASK_MAX_PLAYERS) && !ar.U16(m.max_players)) return false;
	if ((m.field_mask & SET_MASK_SHARE_CODE) && !ar.U8(m.share_code)) return false;
	return true;
}

bool EncodeGameModPlayer(BinaryWriter& w, const MsgGameModPlayer& m) {
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.U8(m.action) && ar.U32(m.target_player_id)
		&& ar.Str(m.token_or_ban_id, 64) && ar.U32(m.duration_sec) && ar.Str(m.reason, 256);
}

bool EncodeGameBroadcast(BinaryWriter& w, const MsgGameBroadcast& m) {
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.U8(m.kind) && ar.Str(m.text, 512);
}

bool EncodeGameQuery(BinaryWriter& w, const MsgGameQuery& m) {
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.U8(m.kind) && ar.U32(m.target_id)
		&& ar.Str(m.target_str, 128) && ar.U16(m.offset) && ar.U16(m.limit);
}

bool EncodeRoomMod(BinaryWriter& w, const MsgRoomMod& m) {
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.I32(m.room_id) && ar.U8(m.action)
		&& ar.U8(m.moderated) && ar.Str(m.ns_or_lock, 128) && ar.Str(m.key, 256);
}

bool EncodePartyOp(BinaryWriter& w, const MsgPartyOp& m) {
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.U8(m.action) && ar.U32(m.party_id) && ar.U32(m.target_player_id)
		&& ar.Str(m.name_or_target, 128) && ar.Str(m.password, 64) && ar.Str(m.description, 512);
}

bool EncodeBlockOp(BinaryWriter& w, const MsgBlockOp& m) {
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.U8(m.action) && ar.U32(m.target_player_id) && ar.Str(m.target_str, 128);
}

bool EncodeReportSubmit(BinaryWriter& w, const MsgReportSubmit& m) {
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.U32(m.target_player_id) && ar.U32(m.msg_id) && ar.Str(m.reason, 256);
}

bool DecodeReportNotice(BinaryReader& r, MsgReportNotice& m) {
	ReadArchive ar{r};
	return ar.U32(m.report_id) && ar.U32(m.reporter_id) && ar.Str(m.reporter_name, MAX_DISPLAY_NAME_BYTES)
		&& ar.U32(m.target_id) && ar.Str(m.target_name, MAX_DISPLAY_NAME_BYTES)
		&& ar.U32(m.msg_id) && ar.Str(m.msg_text, 512) && ar.Str(m.reason, 256)
		&& ar.I64(m.timestamp) && ar.AtEnd();
}

bool EncodeAdminCmd(BinaryWriter& w, const MsgAdminCmd& m) {
	WriteArchive ar{w};
	return ar.U32(m.request_id) && ar.U8(m.target_kind) && ar.U32(m.lobby_id)
		&& ar.I32(m.room_id) && ar.U32(m.player_id) && ar.Str(m.channel, 128) && ar.Bytes(m.cmd_payload, 512);
}

} // namespace Multiplayer
