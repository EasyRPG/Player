#ifndef EP_MULTIPLAYER_MP_SYNC_HELPERS_H
#define EP_MULTIPLAYER_MP_SYNC_HELPERS_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include "multiplayer/protocol.h"

namespace Multiplayer {

inline int FloorDiv(int v, int d) {
	int q = v / d;
	int r = v % d;
	if (r != 0 && r < 0) --q;
	return q;
}

inline int WrapMapDelta(int d, bool loop, int span) {
	if (!loop || span <= 0) return d;
	d %= span;
	if (d > span / 2) return d - span;
	if (d < -span / 2) return d + span;
	return d;
}

template <typename Fn>
inline void ForEachMapLoopOffset(bool lx, bool ly, int wx, int wy, bool include_center, Fn&& fn) {
	for (int dy = (ly ? -1 : 0); dy <= (ly ? 1 : 0); ++dy) {
		for (int dx = (lx ? -1 : 0); dx <= (lx ? 1 : 0); ++dx) {
			if (!include_center && dx == 0 && dy == 0) continue;
			fn(dx * wx, dy * wy);
		}
	}
}

struct StepCommand {
	enum class Kind : uint8_t { Step = 0, Teleport = 1, Jump = 2, Facing = 3, VisualState = 4 };
	Kind kind = Kind::Step;
	int32_t x = 0;
	int32_t y = 0;
	uint8_t facing = 2;
	ActorVisualState visual_state{};
};

inline void PushStepCommand(std::deque<StepCommand>& q, StepCommand cmd, size_t max_len) {
	if (cmd.kind == StepCommand::Kind::Teleport) {
		// Preserve queued Facing/VisualState updates while dropping stale movement steps.
		q.erase(std::remove_if(q.begin(), q.end(), [](const StepCommand& c) {
			return c.kind == StepCommand::Kind::Step || c.kind == StepCommand::Kind::Jump || c.kind == StepCommand::Kind::Teleport;
		}), q.end());
		q.push_back(cmd);
		return;
	}
	// Coalesce consecutive Facing or VisualState updates at the tail so causal order
	// relative to Step/Jump is preserved without bloating the queue.
	if ((cmd.kind == StepCommand::Kind::Facing || cmd.kind == StepCommand::Kind::VisualState)
		&& !q.empty() && q.back().kind == cmd.kind) {
		q.back() = cmd;
		return;
	}
	if (cmd.kind != StepCommand::Kind::Facing && cmd.kind != StepCommand::Kind::VisualState && max_len > 0) {
		size_t move_count = static_cast<size_t>(std::count_if(q.begin(), q.end(), [](const StepCommand& c) {
			return c.kind == StepCommand::Kind::Step || c.kind == StepCommand::Kind::Jump;
		}));
		if (move_count >= max_len) {
			auto it = std::find_if(q.begin(), q.end(), [](const StepCommand& c) {
				return c.kind == StepCommand::Kind::Step;
			});
			if (it != q.end()) {
				q.erase(it);
			} else {
				auto jit = std::find_if(q.begin(), q.end(), [](const StepCommand& c) {
					return c.kind == StepCommand::Kind::Jump;
				});
				if (jit != q.end()) q.erase(jit);
			}
		}
	}
	if (q.size() >= 64u) {
		auto it = std::find_if(q.begin(), q.end(), [](const StepCommand& c) {
			return c.kind == StepCommand::Kind::Step || c.kind == StepCommand::Kind::Jump;
		});
		if (it != q.end()) q.erase(it);
		else q.pop_front();
	}
	q.push_back(cmd);
}

class FlashCoalescer {
public:
	static constexpr uint64_t kMaxRepeatingFlashGap = 2;
	enum class Phase { Idle, SingleSent, Repeating };

	void Reset() {
		tick = 0;
		last_sent_tick = 0;
		phase = Phase::Idle;
		cached = FlashParams{};
		has_pending = false;
		pending = FlashParams{};
	}

	void QueueLocalFlash(const FlashParams& fp) {
		pending = fp;
		has_pending = true;
	}

	std::optional<FlashMode> FlushTick(FlashParams& out_fp) {
		std::optional<FlashMode> result;
		if (has_pending) {
			const FlashParams fp = pending;
			has_pending = false;
			out_fp = fp;
			const bool within_gap = (phase != Phase::Idle) && (tick >= last_sent_tick) && ((tick - last_sent_tick) <= kMaxRepeatingFlashGap);
			if (within_gap && fp == cached) {
				last_sent_tick = tick;
				if (phase == Phase::SingleSent) {
					phase = Phase::Repeating;
					result = FlashMode::REPEATING_START;
				}
			} else if (within_gap && phase == Phase::Repeating) {
				cached = fp;
				last_sent_tick = tick;
				result = FlashMode::REPEATING_START;
			} else {
				cached = fp;
				last_sent_tick = tick;
				phase = Phase::SingleSent;
				result = FlashMode::ONCE;
			}
		} else if (phase != Phase::Idle && tick > last_sent_tick && (tick - last_sent_tick) > kMaxRepeatingFlashGap) {
			if (phase == Phase::Repeating) {
				out_fp = FlashParams{};
				result = FlashMode::REPEATING_STOP;
			}
			phase = Phase::Idle;
		}
		++tick;
		return result;
	}

private:
	uint64_t tick = 0;
	uint64_t last_sent_tick = 0;
	Phase phase = Phase::Idle;
	FlashParams cached;
	bool has_pending = false;
	FlashParams pending;
};

// Returns false on >255 vars, >4096B str, invalid UTF-8, or trailing bytes.
inline bool EncodeVarPacket(const std::vector<int32_t>& vals, std::string_view str, std::vector<uint8_t>& out) {
	out.clear();
	if (vals.size() > 255u || str.size() > MAX_VAR_PACKET_STR_BYTES) return false;
	BinaryWriter bw;
	bw.WriteU8(static_cast<uint8_t>(vals.size()));
	for (int32_t v : vals) bw.WriteI32(v);
	if (!bw.WriteStr(str)) return false;
	out = bw.Take();
	return true;
}

inline bool DecodeVarPacket(
	const uint8_t* data,
	size_t size,
	std::vector<int32_t>& out_vals,
	std::string* out_str = nullptr,
	size_t max_vars = 255)
{
	BinaryReader br(data, size);
	uint8_t n = 0;
	if (max_vars == 0 || max_vars > 255u) max_vars = 255u;
	if (!br.ReadU8(n) || n > max_vars) return false;
	out_vals.resize(n);
	for (uint8_t i = 0; i < n; ++i) {
		if (!br.ReadI32(out_vals[i])) return false;
	}
	std::string s;
	if (!br.ReadStr(s, MAX_VAR_PACKET_STR_BYTES) || !br.AtEnd()) return false;
	if (out_str) *out_str = std::move(s);
	return true;
}

} // namespace Multiplayer

#endif
