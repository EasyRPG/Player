#include "multiplayer/whitelist.h"
#include "utils.h"
#include <algorithm>
#include <cctype>
#include <limits>

namespace Multiplayer {

std::vector<std::string> ParseEscapedCsv(std::string_view input, bool lowercase, bool trim_items) {
	std::vector<std::string> result;
	if (input.empty()) return result;

	std::string current;
	auto flush = [&]() {
		std::string_view piece = trim_items ? Utils::TrimWhitespace(current) : std::string_view(current);
		if (!piece.empty()) {
			std::string item(piece);
			if (lowercase) Utils::LowerCaseInPlace(item);
			result.push_back(std::move(item));
		}
		current.clear();
	};

	for (size_t i = 0; i < input.size(); ++i) {
		char c = input[i];
		if (c == '\\') {
			if (i + 1 < input.size() && (input[i + 1] == ',' || input[i + 1] == '\\')) {
				current.push_back(input[++i]);
				continue;
			}
			current.push_back('\\');
		} else if (c == ',') {
			flush();
		} else {
			current.push_back(c);
		}
	}
	flush();
	return result;
}

std::string JoinEscapedCsv(const std::vector<std::string>& items) {
	std::string out;
	for (size_t i = 0; i < items.size(); ++i) {
		if (i > 0) out.push_back(',');
		for (char c : items[i]) {
			if (c == '\\' || c == ',') out.push_back('\\');
			out.push_back(c);
		}
	}
	return out;
}

bool ParseStrictUint32(std::string_view sv, uint32_t& out) {
	if (sv.empty()) return false;
	uint64_t val = 0;
	for (char c : sv) {
		if (!std::isdigit(static_cast<unsigned char>(c))) return false;
		val = val * 10 + static_cast<uint64_t>(c - '0');
		if (val > 0xFFFFFFFFull) return false;
	}
	out = static_cast<uint32_t>(val);
	return true;
}

std::vector<std::pair<std::string, std::string>> ParseChannelRulePairs(std::string_view input) {
	std::vector<std::pair<std::string, std::string>> out;
	size_t start = 0;
	while (start <= input.size()) {
		size_t semi = input.find(';', start);
		if (semi == std::string_view::npos) semi = input.size();
		std::string_view entry = Utils::TrimWhitespace(input.substr(start, semi - start));
		size_t eq = entry.find('=');
		if (eq != std::string_view::npos && eq > 0) {
			std::string ch(Utils::TrimWhitespace(entry.substr(0, eq)));
			std::string codes(Utils::TrimWhitespace(entry.substr(eq + 1)));
			if (!ch.empty()) out.emplace_back(std::move(ch), std::move(codes));
		}
		start = semi + 1;
	}
	return out;
}

bool GlobMatch(std::string_view pat, std::string_view s) {
	size_t pi = 0, si = 0;
	size_t star_idx = std::string_view::npos, match_idx = 0;
	while (si < s.size()) {
		if (pi < pat.size() && pat[pi] == s[si]) {
			++pi; ++si;
		} else if (pi < pat.size() && pat[pi] == '*') {
			star_idx = pi++;
			match_idx = si;
		} else if (star_idx != std::string_view::npos) {
			pi = star_idx + 1;
			si = ++match_idx;
		} else {
			return false;
		}
	}
	while (pi < pat.size() && pat[pi] == '*') ++pi;
	return pi == pat.size();
}

namespace {
using Range = EventCommandFilter::Range;

std::vector<Range> NormalizeIntervals(std::vector<Range> in) {
	if (in.empty()) return {};
	std::sort(in.begin(), in.end(), [](const Range& a, const Range& b) {
		return (a.lo != b.lo) ? (a.lo < b.lo) : (a.hi < b.hi);
	});
	std::vector<Range> out;
	for (Range r : in) {
		if (r.lo == 0) r.lo = 1;
		if (r.lo > r.hi) continue;
		constexpr uint32_t kMax = std::numeric_limits<uint32_t>::max();
		if (out.empty() || (out.back().hi < kMax && r.lo > out.back().hi + 1)) {
			out.push_back(r);
		} else if (r.hi > out.back().hi) {
			out.back().hi = r.hi;
		}
	}
	return out;
}

std::vector<Range> SubtractIntervals(const std::vector<Range>& allow, const std::vector<Range>& deny) {
	if (allow.empty() || deny.empty()) return allow;
	std::vector<Range> out;
	size_t j = 0;
	for (const auto& a : allow) {
		uint32_t cur_lo = a.lo;
		while (j < deny.size() && deny[j].hi < cur_lo) ++j;
		for (size_t k = j; k < deny.size() && deny[k].lo <= a.hi; ++k) {
			const auto& d = deny[k];
			if (d.lo > cur_lo) out.push_back({cur_lo, d.lo - 1});
			if (d.hi >= a.hi) { cur_lo = 0; break; }
			cur_lo = d.hi + 1;
		}
		if (cur_lo != 0 && cur_lo <= a.hi) out.push_back({cur_lo, a.hi});
	}
	return out;
}
} // namespace

EventCommandFilter EventCommandFilter::Parse(std::string_view input) {
	std::vector<Range> allow, deny;
	constexpr uint32_t kMax = std::numeric_limits<uint32_t>::max();
	for (std::string_view tok : ParseEscapedCsv(input, false, true)) {
		if (tok.empty()) continue;
		bool negate = false;
		if (tok.front() == '!') {
			negate = true;
			tok = Utils::TrimWhitespace(tok.substr(1));
			if (tok.empty()) continue;
		}
		auto& dst = negate ? deny : allow;
		if (tok == "*") {
			dst.push_back({1, kMax});
			continue;
		}
		size_t first_dash = tok.find('-');
		if (first_dash != std::string_view::npos) {
			if (tok.find('-', first_dash + 1) != std::string_view::npos) continue;
			uint32_t a = 0, b = 0;
			if (ParseStrictUint32(Utils::TrimWhitespace(tok.substr(0, first_dash)), a)
				&& ParseStrictUint32(Utils::TrimWhitespace(tok.substr(first_dash + 1)), b)
				&& a > 0 && b > 0) {
				if (a > b) std::swap(a, b);
				dst.push_back({a, b});
			}
			continue;
		}
		uint32_t v = 0;
		if (ParseStrictUint32(tok, v) && v > 0) {
			dst.push_back({v, v});
		}
	}
	EventCommandFilter f;
	f.intervals = SubtractIntervals(NormalizeIntervals(std::move(allow)), NormalizeIntervals(std::move(deny)));
	return f;
}

bool EventCommandFilter::IsAllowed(uint32_t code) const {
	if (code == 0 || intervals.empty()) return false;
	size_t lo = 0, hi = intervals.size();
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;
		const auto& r = intervals[mid];
		if (code < r.lo) hi = mid;
		else if (code > r.hi) lo = mid + 1;
		else return true;
	}
	return false;
}

EventCommandFilter EventCommandFilter::Intersect(const EventCommandFilter& other) const {
	EventCommandFilter out;
	size_t i = 0, j = 0;
	while (i < intervals.size() && j < other.intervals.size()) {
		const auto& a = intervals[i];
		const auto& b = other.intervals[j];
		uint32_t lo = std::max(a.lo, b.lo);
		uint32_t hi = std::min(a.hi, b.hi);
		if (lo <= hi) out.intervals.push_back({lo, hi});
		if (a.hi < b.hi) ++i;
		else ++j;
	}
	return out;
}

EventCommandFilter EventCommandFilter::Union(const EventCommandFilter& other) const {
	if (intervals.empty()) return other;
	if (other.intervals.empty()) return *this;
	std::vector<Range> combined = intervals;
	combined.insert(combined.end(), other.intervals.begin(), other.intervals.end());
	EventCommandFilter out;
	out.intervals = NormalizeIntervals(std::move(combined));
	return out;
}

std::string EventCommandFilter::CanonicalString() const {
	if (intervals.empty()) return {};
	constexpr uint32_t kMax = std::numeric_limits<uint32_t>::max();
	if (intervals.size() == 1 && intervals[0].lo == 1 && intervals[0].hi == kMax) return "*";
	std::string out;
	for (size_t i = 0; i < intervals.size(); ++i) {
		if (i > 0) out.push_back(',');
		if (intervals[i].lo == intervals[i].hi) out += std::to_string(intervals[i].lo);
		else out += std::to_string(intervals[i].lo) + "-" + std::to_string(intervals[i].hi);
	}
	return TruncateCommandCodes(out, 512);
}

NameRuleFilter NameRuleFilter::Parse(std::string_view input) {
	NameRuleFilter f;
	std::unordered_set<std::string> seen_allow, seen_deny;
	for (std::string& tok : ParseEscapedCsv(input, true, true)) {
		if (tok.empty()) continue;
		if (tok.front() == '!') {
			std::string sub(Utils::TrimWhitespace(std::string_view(tok).substr(1)));
			if (sub.empty()) continue;
			if (sub == "*") return NameRuleFilter{};
			if (seen_deny.insert(sub).second) {
				f.raw_deny.push_back(sub);
				if (sub.find('*') != std::string::npos) f.glob_deny.push_back(std::move(sub));
				else f.exact_deny.insert(std::move(sub));
			}
			continue;
		}
		if (tok == "*") {
			f.allow_all = true;
			f.raw_allow = {"*"};
			f.exact_allow.clear();
			f.glob_allow.clear();
			continue;
		}
		if (!f.allow_all && seen_allow.insert(tok).second) {
			f.raw_allow.push_back(tok);
			if (tok.find('*') != std::string::npos) f.glob_allow.push_back(std::move(tok));
			else f.exact_allow.insert(std::move(tok));
		}
	}
	if (!f.allow_all && f.raw_allow.empty()) return NameRuleFilter{};
	return f;
}

bool NameRuleFilter::IsAllowed(std::string_view name) const {
	if (name.empty() || IsEmpty()) return false;
	std::string ln = Utils::LowerCase(name);
	if (exact_deny.find(ln) != exact_deny.end()) return false;
	for (const auto& gd : glob_deny) {
		if (GlobMatch(gd, ln)) return false;
	}
	if (allow_all) return true;
	if (exact_allow.find(ln) != exact_allow.end()) return true;
	for (const auto& ga : glob_allow) {
		if (GlobMatch(ga, ln)) return true;
	}
	return false;
}

std::string NameRuleFilter::CanonicalString() const {
	if (IsEmpty()) return {};
	std::vector<std::string> parts = raw_allow;
	for (const auto& d : raw_deny) parts.push_back("!" + d);
	std::string s = JoinEscapedCsv(parts);
	if (s.size() > MAX_RULE_STRING_BYTES) s = TruncateCommandCodes(s, MAX_RULE_STRING_BYTES);
	return s;
}

bool IsSafeAssetName(std::string_view name) {
	if (name.empty() || name.front() == '.') return false;
	for (unsigned char c : name) {
		if (c < 0x20 || c == 0x7F || c == '/' || c == '\\' || c == ':' || c == '\0') return false;
	}
	return true;
}

std::string NormalizeSoundName(std::string_view name) {
	std::string norm = Utils::LowerCase(name);
	std::replace(norm.begin(), norm.end(), '\\', '/');
	return norm;
}

bool IsScriptOrLinkSound(std::string_view name) {
	std::string lower = Utils::LowerCase(name);
	return EndsWith(lower, ".script") || EndsWith(lower, ".link");
}

bool IsSafeSoundName(std::string_view name) {
	if (name.empty() || name.front() == '/' || name.front() == '\\') return false;
	for (unsigned char c : name) {
		if (c < 0x20 || c == 0x7F || c == ':' || c == '\0') return false;
	}
	std::string norm = NormalizeSoundName(name);
	if (IsScriptOrLinkSound(norm)) return false;
	size_t start = 0;
	while (start <= norm.size()) {
		size_t slash = norm.find('/', start);
		if (slash == std::string::npos) slash = norm.size();
		std::string_view seg(norm.data() + start, slash - start);
		if (seg.empty() || seg == "." || seg == ".." || seg.front() == '.') return false;
		start = slash + 1;
	}
	return true;
}

bool IsServerOnlyNamespace(std::string_view ch) {
	std::string l = Utils::LowerCase(Utils::TrimWhitespace(ch));
	return StartsWith(l, "srv:") || StartsWith(l, "sys:") || l == "easyrpg:cmd" || StartsWith(l, "easyrpg:cmd:");
}

bool IsOwnNamespace(std::string_view ch) {
	std::string l = Utils::LowerCase(Utils::TrimWhitespace(ch));
	return StartsWith(l, "own:");
}

bool IsReservedNamespace(std::string_view ch) {
	return IsServerOnlyNamespace(ch) || IsOwnNamespace(ch);
}

WhitelistPolicy::WhitelistPolicy(RoomPolicy in_policy)
	: policy(std::move(in_policy))
{
	RebuildIndex();
}

void WhitelistPolicy::RebuildIndex() {
	if (policy.picture_limit == 0) policy.picture_limit = 1000;
	sp_maps_filter = EventCommandFilter::Parse(policy.sp_maps);
	pic_filter = NameRuleFilter::Parse(policy.pictures);
	std::string norm_sounds = policy.sounds;
	std::replace(norm_sounds.begin(), norm_sounds.end(), '\\', '/');
	sound_filter = NameRuleFilter::Parse(norm_sounds);
	battle_anim_filter = EventCommandFilter::Parse(policy.battle_anim_ids);
	custom_filter = NameRuleFilter::Parse(policy.custom_channels);
	kv_filter = NameRuleFilter::Parse(policy.room_kv_namespaces);

	pic_exact_rules.clear();
	pic_prefix_rules.clear();
	has_pic_wildcard_rule = false;
	for (const auto& [entry, rule] : ParseChannelRulePairs(policy.picture_ids_rules)) {
		std::string key = Utils::LowerCase(entry);
		auto flt = EventCommandFilter::Parse(rule);
		if (key == "*") {
			has_pic_wildcard_rule = true;
			pic_wildcard_rule = std::move(flt);
		} else if (key.back() == '*') {
			pic_prefix_rules.push_back({key.substr(0, key.size() - 1), std::move(flt)});
		} else if (key.back() == '_') {
			pic_prefix_rules.push_back({key, std::move(flt)});
		} else {
			pic_exact_rules[std::move(key)] = std::move(flt);
		}
	}
	std::sort(pic_prefix_rules.begin(), pic_prefix_rules.end(), [](const PrefixRule& a, const PrefixRule& b) {
		return a.prefix.size() > b.prefix.size();
	});
}

bool WhitelistPolicy::IsMapExcluded(int32_t room_id) const {
	return room_id >= 1 && sp_maps_filter.IsAllowed(static_cast<uint32_t>(room_id));
}

bool WhitelistPolicy::IsPictureNameAllowed(std::string_view name) const {
	if (!policy.allow_pictures || !IsSafeAssetName(name)) return false;
	return pic_filter.IsAllowed(name);
}

const EventCommandFilter* WhitelistPolicy::FindPicRule(const std::string& lower_name) const {
	auto exact = pic_exact_rules.find(lower_name);
	if (exact != pic_exact_rules.end()) return &exact->second;
	for (const auto& pr : pic_prefix_rules) {
		if (StartsWith(lower_name, pr.prefix)) return &pr.filter;
	}
	return has_pic_wildcard_rule ? &pic_wildcard_rule : nullptr;
}

bool WhitelistPolicy::IsPictureIdAllowed(std::string_view name, uint16_t pic_id) const {
	if (pic_id == 0 || pic_id > policy.picture_limit || !IsPictureNameAllowed(name)) return false;
	if (const auto* r = FindPicRule(Utils::LowerCase(name))) {
		return r->IsAllowed(pic_id);
	}
	return true;
}

bool WhitelistPolicy::IsSoundAllowed(std::string_view name) const {
	if (!policy.allow_se || !IsSafeSoundName(name)) return false;
	return sound_filter.IsAllowed(NormalizeSoundName(name));
}

bool WhitelistPolicy::IsBattleAnimAllowed(uint32_t anim_id) const {
	if (!policy.allow_battle_anims || anim_id == 0) return false;
	return battle_anim_filter.IsAllowed(anim_id);
}

bool WhitelistPolicy::IsCustomChannelAllowed(std::string_view channel) const {
	if (!policy.allow_custom_events || channel.empty()) return false;
	return custom_filter.IsAllowed(channel);
}

bool WhitelistPolicy::IsRoomKVAllowed(std::string_view ns) const {
	if (!policy.allow_room_kv || ns.empty()) return false;
	return kv_filter.IsAllowed(ns);
}

std::string WhitelistPolicy::IntersectCommandCodes(std::string_view req, std::string_view ceil_codes) {
	return EventCommandFilter::Parse(req).Intersect(EventCommandFilter::Parse(ceil_codes)).CanonicalString();
}

} // namespace Multiplayer
