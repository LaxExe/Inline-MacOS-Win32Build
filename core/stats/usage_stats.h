#pragma once

#include <cstdint>
#include <map>
#include <string>

// How many corrections Inline made, by day. Only counts are ever stored, never words.
class UsageStats {
public:
    void add(int64_t day, uint64_t corrections); // day = whole days since 1970 in local time
    uint64_t onDay(int64_t day) const;
    uint64_t lastSevenDays(int64_t today) const;
    uint64_t total() const { return total_; }

    std::string serialize() const;
    static UsageStats parse(const std::string& text); // tolerant: anything unreadable counts as zero

private:
    std::map<int64_t, uint64_t> byDay_; // the last 31 days
    uint64_t total_ = 0;
};
