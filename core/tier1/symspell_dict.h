#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <optional>
#include <cstdint>

struct Suggestion {
    std::wstring term;
    int distance = 0;
    int64_t count = 0;
};

struct BigramContinuation {
    std::wstring nextWord;
    int64_t count = 0;
    double probability = 0.0;
};

class SymSpellDict {
public:
    SymSpellDict(int maxEditDistance = 2, int prefixLength = 7);

    bool loadDictionary(const std::string& corpusPath, int termIndex = 0, int countIndex = 1);
    bool loadBigramDictionary(const std::string& corpusPath);
    void mergePersonalDictionary(const std::vector<std::pair<std::wstring, int64_t>>& personalEntries);
    void addWord(const std::wstring& word, int64_t count);

    std::vector<Suggestion> lookup(const std::wstring& input, int maxEditDistance) const;
    bool hasWord(const std::wstring& word) const;
    int64_t getFrequency(const std::wstring& word) const;
    int64_t getBigramFrequency(const std::wstring& word1, const std::wstring& word2) const;

    std::vector<Suggestion> completePrefix(const std::wstring& prefix, const std::wstring& prevWord = L"", size_t maxResults = 5) const;
    std::vector<BigramContinuation> getNextWords(const std::wstring& prevWord, size_t maxResults = 5) const;

    size_t wordCount() const { return words_.size(); }
    size_t bigramCount() const { return bigrams_.size(); }

private:
    int maxEditDistance_;
    int prefixLength_;

    std::vector<std::pair<std::wstring, int64_t>> wordList_;
    std::unordered_map<std::wstring, uint32_t> words_;

    // Maps every "word with up to two letters removed" to the words it came from. There are about two million such
    // pairs, so they are packed into one sorted array of (40-bit hash, 24-bit word id) instead of a hash map, which
    // takes roughly a tenth of the memory. A hash collision only adds a candidate that the edit distance check then
    // rejects. Words learned while running go to the small map.
    std::vector<uint64_t> deleteIndex_;
    std::unordered_map<std::wstring, std::vector<uint32_t>> deletes_;
    bool bulkLoading_ = false;
    void addDelete(const std::wstring& key, uint32_t wordId);
    template <typename Fn> void forEachDeleteMatch(const std::wstring& key, Fn&& fn) const;
    std::unordered_map<std::wstring, std::vector<uint32_t>> prefixIndex_;
    std::unordered_map<std::string, int64_t> bigrams_;
    struct NextWordBucket {
        int64_t totalCount = 0;
        std::vector<std::pair<std::wstring, int64_t>> topNext;
    };
    std::unordered_map<std::string, NextWordBucket> bigramNext_;

    mutable std::vector<uint32_t> seenStamp_;
    mutable uint32_t currentStamp_ = 0;

    void createDeletes(uint32_t wordId);
    void getDeletes(const std::wstring& word, int editDistance, std::unordered_set<std::wstring>& result) const;
};

int damerauLevenshteinDistance(const std::wstring& s1, const std::wstring& s2);
