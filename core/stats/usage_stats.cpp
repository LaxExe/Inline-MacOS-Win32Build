#include "core/stats/usage_stats.h"
#include <sstream>

void UsageStats::add(int64_t day, uint64_t corrections) {
    if (corrections == 0) return;
    byDay_[day] += corrections;
    total_ += corrections;
    while (!byDay_.empty() && byDay_.begin()->first < day - 30) byDay_.erase(byDay_.begin());
}

uint64_t UsageStats::onDay(int64_t day) const {
    const auto it = byDay_.find(day);
    return it == byDay_.end() ? 0 : it->second;
}

uint64_t UsageStats::lastSevenDays(int64_t today) const {
    uint64_t sum = 0;
    for (const auto& [day, n] : byDay_) if (day > today - 7 && day <= today) sum += n;
    return sum;
}

std::string UsageStats::serialize() const {
    std::ostringstream out;
    out << "inline-stats 1\ntotal " << total_ << '\n';
    for (const auto& [day, n] : byDay_) out << day << ' ' << n << '\n';
    return out.str();
}

UsageStats UsageStats::parse(const std::string& text) {
    UsageStats s;
    std::istringstream in(text);
    std::string magic, version, label;
    uint64_t total = 0;
    if (!(in >> magic >> version >> label >> total) || magic != "inline-stats" || label != "total") return s;
    int64_t day;
    uint64_t n, sum = 0;
    while (in >> day >> n) { s.byDay_[day] = n; sum += n; }
    s.total_ = total < sum ? sum : total;
    return s;
}
