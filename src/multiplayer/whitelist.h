#ifndef EP_MULTIPLAYER_WHITELIST_H
#define EP_MULTIPLAYER_WHITELIST_H

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "multiplayer/protocol.h"

namespace Multiplayer {

std::vector<std::string> ParseEscapedCsv(std::string_view input, bool lowercase = false, bool trim_items = true);
std::string JoinEscapedCsv(const std::vector<std::string>& items);
std::vector<std::pair<std::string, std::string>> ParseChannelRulePairs(std::string_view input);
bool ParseStrictUint32(std::string_view sv, uint32_t& out);
bool IsSafeAssetName(std::string_view name);
bool IsSafeSoundName(std::string_view name);
bool IsScriptOrLinkSound(std::string_view name);
bool IsServerOnlyNamespace(std::string_view ch);
bool IsOwnNamespace(std::string_view ch);
bool IsReservedNamespace(std::string_view ch);
std::string NormalizeSoundName(std::string_view name);
bool GlobMatch(std::string_view pat, std::string_view s);

// Sorted disjoint inclusive [lo, hi] intervals (lo >= 1) for numeric CSV rules (*, N, !N, A-N, !A-N).
class EventCommandFilter {
public:
	struct Range {
		uint32_t lo = 0;
		uint32_t hi = 0;
	};

	static EventCommandFilter Parse(std::string_view input);
	bool IsEmpty() const { return intervals.empty(); }
	bool IsAllowed(uint32_t code) const;
	EventCommandFilter Intersect(const EventCommandFilter& other) const;
	EventCommandFilter Union(const EventCommandFilter& other) const;
	std::string CanonicalString() const;

private:
	std::vector<Range> intervals;
};

// Case-insensitive named CSV rules supporting *, exact, glob (*), and !negation.
class NameRuleFilter {
public:
	static NameRuleFilter Parse(std::string_view input);
	bool IsEmpty() const { return !allow_all && raw_allow.empty(); }
	bool IsAllowed(std::string_view name) const;
	std::string CanonicalString() const;

private:
	bool allow_all = false;
	std::unordered_set<std::string> exact_allow;
	std::vector<std::string> glob_allow;
	std::unordered_set<std::string> exact_deny;
	std::vector<std::string> glob_deny;
	std::vector<std::string> raw_allow;
	std::vector<std::string> raw_deny;
};

class WhitelistPolicy {
public:
	WhitelistPolicy() = default;
	explicit WhitelistPolicy(RoomPolicy policy);

	const RoomPolicy& GetPolicy() const { return policy; }

	bool IsMapExcluded(int32_t room_id) const;
	bool IsPictureNameAllowed(std::string_view name) const;
	bool IsPictureIdAllowed(std::string_view name, uint16_t pic_id) const;
	bool IsSoundAllowed(std::string_view name) const;
	bool IsBattleAnimAllowed(uint32_t anim_id) const;
	bool IsCustomChannelAllowed(std::string_view channel) const;
	bool IsRoomKVAllowed(std::string_view ns) const;

	static std::string IntersectCommandCodes(std::string_view req, std::string_view ceil_codes);

private:
	struct PrefixRule {
		std::string prefix;
		EventCommandFilter filter;
	};
	void RebuildIndex();
	const EventCommandFilter* FindPicRule(const std::string& lower_name) const;

	RoomPolicy policy;
	EventCommandFilter sp_maps_filter;
	NameRuleFilter pic_filter;
	NameRuleFilter sound_filter;
	EventCommandFilter battle_anim_filter;
	NameRuleFilter custom_filter;
	NameRuleFilter kv_filter;
	std::unordered_map<std::string, EventCommandFilter> pic_exact_rules;
	std::vector<PrefixRule> pic_prefix_rules;
	bool has_pic_wildcard_rule = false;
	EventCommandFilter pic_wildcard_rule;
};

} // namespace Multiplayer

#endif
