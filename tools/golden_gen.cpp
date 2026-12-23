// Emits a deterministic transcript of the Tier-1 corrector and the instant predictor over a large
// synthetic typo corpus. The same transcript must come out of every platform and toolchain.
#include "core/predict/ngram_predictor.h"
#include "core/tier1/corrector.h"
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

static std::string utf8(const std::wstring& ws) {
    std::string out;
    for (wchar_t wc : ws) {
        const uint32_t c = static_cast<uint32_t>(wc);
        if (c < 0x80) out.push_back(static_cast<char>(c));
        else if (c < 0x800) { out.push_back(static_cast<char>(0xC0 | (c >> 6))); out.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
        else { out.push_back(static_cast<char>(0xE0 | (c >> 12))); out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
    }
    return out;
}

// xorshift: std::mt19937 distributions differ between standard libraries, this does not.
struct Rng {
    uint64_t s;
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    size_t below(size_t n) { return static_cast<size_t>(next() % n); }
};

static std::wstring mutate(std::wstring w, Rng& rng) {
    static const std::wstring kLetters = L"abcdefghijklmnopqrstuvwxyz";
    const size_t i = rng.below(w.size());
    switch (rng.below(6)) {
        case 0: if (w.size() > 1) w.erase(i, 1); break;
        case 1: w.insert(w.begin() + static_cast<std::ptrdiff_t>(i), kLetters[rng.below(26)]); break;
        case 2: w[i] = kLetters[rng.below(26)]; break;
        case 3: if (i + 1 < w.size()) std::swap(w[i], w[i + 1]); break;
        case 4: w.insert(w.begin() + static_cast<std::ptrdiff_t>(i), w[i]); break;
        default: if (w[0] >= L'a' && w[0] <= L'z') w[0] = static_cast<wchar_t>(w[0] - 32); break;
    }
    return w;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "dictionaries";
    const std::string outPath = argc > 2 ? argv[2] : "golden.tsv";
    SymSpellDict dict;
    if (!dict.loadDictionary(dir + "/frequency_dictionary_en_82_765.txt") ||
        !dict.loadBigramDictionary(dir + "/frequency_bigramdictionary_en_243_342.txt")) {
        std::cerr << "dictionary load failed\n";
        return 1;
    }

    std::vector<std::wstring> words;
    std::ifstream in(dir + "/frequency_dictionary_en_82_765.txt", std::ios::binary);
    for (std::string line; std::getline(in, line) && words.size() < 20000;) {
        const std::string w = line.substr(0, line.find(' '));
        bool ascii = !w.empty();
        for (char c : w) ascii = ascii && c >= 'a' && c <= 'z';
        if (ascii) words.emplace_back(w.begin(), w.end());
    }

    std::ofstream out(outPath, std::ios::binary);
    Rng rng{0x9E3779B97F4A7C15ULL};
    AppConfig cfg;
    NgramPredictor predictor(dict);
    const wchar_t kDelims[] = {L' ', L'.', L',', L'?'};
    for (int i = 0; i < 24000; ++i) {
        std::wstring typed = words[rng.below(i % 3 ? 3000 : words.size())];
        const size_t edits = rng.below(3);
        for (size_t e = 0; e < edits; ++e) typed = mutate(typed, rng);
        if (rng.below(12) == 0) typed += words[rng.below(500)];
        const std::wstring prev = rng.below(4) ? words[rng.below(2000)] : L"";
        const bool start = rng.below(5) == 0;
        cfg.maxDictionaryEditDistance = 1 + static_cast<int>(rng.below(2));
        cfg.correctionAggressiveness = static_cast<float>(rng.below(3)) * 0.5f;
        const auto r = correctWord(typed, dict, cfg, start, prev, kDelims[rng.below(4)]);
        out << utf8(typed) << '\t' << utf8(prev) << '\t' << start << '\t' << r.didCorrect << '\t'
            << (r.didCorrect ? utf8(r.corrected) : "-") << '\n';
        if (i % 4 == 0) {
            const auto p = predictor.predict({prev.empty() ? L"thank" : prev}, typed.substr(0, 1 + rng.below(4)));
            out << "P\t" << utf8(p.text) << '\t' << p.wordCount << '\n';
        }
    }
    return out.good() ? 0 : 1;
}
