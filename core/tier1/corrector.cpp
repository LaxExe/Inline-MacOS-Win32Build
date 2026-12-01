#include "core/tier1/corrector.h"
#include <cwctype>
#include <algorithm>
#include <cmath>
#include <unordered_set>

static std::wstring toLower(const std::wstring& s) {
    std::wstring res = s;
    for (auto& c : res) c = std::towlower(c);
    return res;
}

static bool isAllUpper(const std::wstring& s) {
    if (s.size() <= 1) return false;
    bool hasAlpha = false;
    for (auto c : s) {
        if (std::iswalpha(c)) {
            hasAlpha = true;
            if (!std::iswupper(c)) return false;
        }
    }
    return hasAlpha;
}

static bool isCapitalized(const std::wstring& s) {
    if (s.empty()) return false;
    return std::iswupper(s[0]);
}

// Detects accidental sticky-shift capitalization like "THis", "HEllo", "WOrld", "DOnt".
// Requires 2 leading uppercase letters followed by >= 2 lowercase letters (never touches "PhD", "iOS", "API").
static bool isStickyShift(const std::wstring& s) {
    if (s.size() < 4) return false;
    if (!std::iswupper(s[0]) || !std::iswupper(s[1])) return false;
    for (size_t i = 2; i < s.size(); ++i) {
        if (std::iswalpha(s[i]) && !std::iswlower(s[i])) return false;
    }
    return std::iswlower(s[2]) && std::iswlower(s[3]);
}

static std::wstring applyCasing(const std::wstring& target, const std::wstring& original) {
    if (original.empty() || target.empty()) return target;
    if (isAllUpper(original)) {
        std::wstring res = target;
        for (auto& c : res) c = std::towupper(c);
        return res;
    }
    if (isStickyShift(original) || isCapitalized(original)) {
        std::wstring res = target;
        res[0] = std::towupper(res[0]);
        return res;
    }
    return target;
}

// True if every character of `small` appears in `big` in order (i.e. `small` is `big` with letters dropped).
static bool isSubsequence(const std::wstring& small, const std::wstring& big) {
    size_t i = 0;
    for (wchar_t c : big) {
        if (i < small.size() && small[i] == c) ++i;
    }
    return i == small.size();
}

// True if `a` and `b` are identical except for one swapped adjacent pair (e.g. "wnat" / "want").
static bool isAdjacentTransposition(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size() || a.size() < 2) return false;
    size_t i = 0;
    while (i < a.size() && a[i] == b[i]) ++i;
    if (i + 1 >= a.size()) return false;
    if (a[i] != b[i + 1] || a[i + 1] != b[i]) return false;
    return a.compare(i + 2, std::wstring::npos, b, i + 2, std::wstring::npos) == 0;
}

// QWERTY neighbours: a substituted letter that sits next to the intended one is a very likely slip.
static bool areKeysAdjacent(wchar_t x, wchar_t y) {
    static const wchar_t* rows[3] = { L"qwertyuiop", L"asdfghjkl", L"zxcvbnm" };
    auto locate = [](wchar_t c, int& row, int& col) {
        for (int r = 0; r < 3; ++r) {
            for (int k = 0; rows[r][k]; ++k) {
                if (rows[r][k] == c) { row = r; col = k; return true; }
            }
        }
        return false;
    };
    int rx, cx, ry, cy;
    if (!locate(x, rx, cx) || !locate(y, ry, cy)) return false;
    if (rx == ry) return std::abs(cx - cy) == 1;
    if (std::abs(rx - ry) != 1) return false;
    int upperCol = (rx < ry) ? cx : cy;
    int lowerCol = (rx < ry) ? cy : cx;
    int off = lowerCol - upperCol;
    return off == 0 || off == -1;
}

static bool isVowel(wchar_t c) {
    return c == L'a' || c == L'e' || c == L'i' || c == L'o' || c == L'u';
}

// Bonus applied on top of the frequency score for candidates whose relationship to the typed text
// matches how human typos actually occur (transpositions, dropped letters, QWERTY neighbor slips,
// vowel confusions, and first/last-letter preservation).
static double typoShapeBonus(const std::wstring& typed, const std::wstring& cand, int distance) {
    double bonus = 0.0;
    if (!typed.empty() && !cand.empty()) {
        if (typed.front() == cand.front()) bonus += 0.55;
        if (typed.back() == cand.back()) bonus += 0.25;
    }

    if (distance == 1) {
        if (isAdjacentTransposition(typed, cand)) return bonus + 2.5;
        if (typed.size() + 1 == cand.size() && isSubsequence(typed, cand)) return bonus + 2.8;   // missing letter
        if (typed.size() == cand.size()) {                                                       // substitution
            for (size_t i = 0; i < typed.size(); ++i) {
                if (typed[i] != cand[i]) {
                    if (areKeysAdjacent(typed[i], cand[i])) return bonus + 1.05;
                    if (isVowel(typed[i]) && isVowel(cand[i])) return bonus + 0.75;              // phonetic vowel slip
                    return bonus;
                }
            }
        }
        if (typed.size() == cand.size() + 1 && isSubsequence(cand, typed)) return bonus + 0.85;  // extra letter
        return bonus;
    }
    if (distance == 2) {
        if (typed.size() + 2 == cand.size() && isSubsequence(typed, cand)) return bonus + 1.25;  // two missing letters
        if (typed.size() == cand.size() + 2 && isSubsequence(cand, typed)) return bonus + 0.65;  // two extra letters
        if (typed.size() == cand.size()) {
            int adjSubs = 0;
            int totalSubs = 0;
            for (size_t i = 0; i < typed.size(); ++i) {
                if (typed[i] != cand[i]) {
                    ++totalSubs;
                    if (areKeysAdjacent(typed[i], cand[i]) || (isVowel(typed[i]) && isVowel(cand[i]))) {
                        ++adjSubs;
                    }
                }
            }
            if (totalSubs == 2 && adjSubs == 2) {
                return bonus + 1.1;
            }
        }
    }
    return bonus;
}

static const std::unordered_map<std::wstring, std::wstring> kCommonExpansions = {
    // Pronoun & apostrophe contractions (including lowercase i'm / i've / i'll / i'd)
    {L"i", L"I"},
    {L"im", L"I'm"},
    {L"i'm", L"I'm"},
    {L"ive", L"I've"},
    {L"i've", L"I've"},
    {L"id", L"I'd"},
    {L"i'd", L"I'd"},
    {L"ill", L"I'll"},
    {L"i'll", L"I'll"},
    {L"dont", L"don't"},
    {L"dont't", L"don't"},
    {L"cant", L"can't"},
    {L"cant't", L"can't"},
    {L"wont", L"won't"},
    {L"wont't", L"won't"},
    {L"didnt", L"didn't"},
    {L"didint", L"didn't"},
    {L"doesnt", L"doesn't"},
    {L"dosent", L"doesn't"},
    {L"doesint", L"doesn't"},
    {L"doenst", L"doesn't"},
    {L"isnt", L"isn't"},
    {L"isint", L"isn't"},
    {L"arent", L"aren't"},
    {L"wasnt", L"wasn't"},
    {L"wasint", L"wasn't"},
    {L"werent", L"weren't"},
    {L"hasnt", L"hasn't"},
    {L"havent", L"haven't"},
    {L"hadnt", L"hadn't"},
    {L"couldnt", L"couldn't"},
    {L"couldint", L"couldn't"},
    {L"shouldnt", L"shouldn't"},
    {L"shouldint", L"shouldn't"},
    {L"wouldnt", L"wouldn't"},
    {L"wouldint", L"wouldn't"},
    {L"theyre", L"they're"},
    {L"youre", L"you're"},
    {L"weve", L"we've"},
    {L"theyve", L"they've"},
    {L"youve", L"you've"},
    {L"whats", L"what's"},
    {L"thats", L"that's"},
    {L"lets", L"let's"},
    {L"theres", L"there's"},
    {L"heres", L"here's"},
    {L"hows", L"how's"},
    {L"whos", L"who's"},
    {L"wheres", L"where's"},
    {L"whens", L"when's"},
    {L"whys", L"why's"},
    {L"hes", L"he's"},
    {L"shes", L"she's"},
    {L"youd", L"you'd"},
    {L"theyd", L"they'd"},
    {L"whod", L"who'd"},
    {L"couldve", L"could've"},
    {L"shouldve", L"should've"},
    {L"wouldve", L"would've"},
    {L"mustnt", L"mustn't"},
    {L"mightnt", L"mightn't"},
    {L"neednt", L"needn't"},
    {L"itll", L"it'll"},
    {L"yall", L"y'all"},
    {L"youll", L"you'll"},
    {L"theyll", L"they'll"},
    {L"aint", L"ain't"},
    {L"oclock", L"o'clock"},

    // Common multi-word splits that SymSpell single-word lookup cannot produce
    {L"alot", L"a lot"},
    {L"thankyou", L"thank you"},
    {L"incase", L"in case"},
    {L"aswell", L"as well"},
    {L"infact", L"in fact"},
    {L"noone", L"no one"},
    {L"idont", L"I don't"},
    {L"icant", L"I can't"},
    {L"iwont", L"I won't"},
    {L"ididnt", L"I didn't"},
    {L"imnot", L"I'm not"},
    {L"iam", L"I am"},
    {L"ineed", L"I need"},

    // High-frequency short slips & classic misspellings
    {L"fo", L"of"},
    {L"og", L"of"},
    {L"ot", L"to"},
    {L"teh", L"the"},
    {L"het", L"the"},
    {L"th", L"the"},
    {L"ths", L"this"},
    {L"intdo", L"into"},
    {L"duto", L"auto"},
    {L"neht", L"next"},
    {L"asw", L"as"},
    {L"wors", L"words"},
    {L"knwo", L"know"},
    {L"smothly", L"smoothly"},
    {L"applicaiton", L"application"},
    {L"nessasry", L"necessary"},
    {L"neccessary", L"necessary"},
    {L"permision", L"permission"},
    {L"troble", L"trouble"},
    {L"imediatly", L"immediately"},
    {L"immediatly", L"immediately"},
    {L"completly", L"completely"},
    {L"unfortunatly", L"unfortunately"},
    {L"definately", L"definitely"},
    {L"recieve", L"receive"},
    {L"seperate", L"separate"},
    {L"tommorow", L"tomorrow"},
    {L"tomorow", L"tomorrow"},
    {L"enviroment", L"environment"},
    {L"goverment", L"government"},
    {L"developement", L"development"},
    {L"managment", L"management"},
    {L"knowlege", L"knowledge"},
    {L"maintenence", L"maintenance"},
    {L"persistant", L"persistent"},
    {L"priviledge", L"privilege"},
    {L"recomend", L"recommend"},
    {L"relevent", L"relevant"},
    {L"sucessful", L"successful"},
    {L"truely", L"truly"},
    {L"usefull", L"useful"},
    {L"wierd", L"weird"},
    {L"freind", L"friend"},
    {L"thier", L"their"},
    {L"untill", L"until"},
    {L"becuase", L"because"},
    {L"beacuse", L"because"},
    {L"becasue", L"because"},
    {L"woudl", L"would"},
    {L"shoudl", L"should"},
    {L"coudl", L"could"},
    {L"autp", L"auto"},
    {L"autpcrreccts", L"autocorrects"}
};

static bool isProtectedNumericOrCodeToken(const std::wstring& typed, const std::wstring& lowerTyped) {
    if (lowerTyped.empty()) return false;

    // Protect identifiers with underscores (snake_case), emails/handles (@), or hex literals (0x...)
    if (lowerTyped.size() >= 3 && lowerTyped[0] == L'0' && lowerTyped[1] == L'x') {
        bool allHex = true;
        for (size_t i = 2; i < lowerTyped.size(); ++i) {
            if (!std::iswxdigit(lowerTyped[i])) { allHex = false; break; }
        }
        if (allHex) return true;
    }
    for (wchar_t c : typed) {
        if (c == L'_' || c == L'@') return true;
    }

    // Protect numeric tokens: pure numbers, English ordinals (1st, 2nd, 3rd, 4th, 21st, 100th),
    // and common numeric units/times (5pm, 10am, 24h, 10px, 100ms, 16gb, 3d, 4k)
    if (std::iswdigit(lowerTyped[0])) {
        size_t digitEnd = 0;
        while (digitEnd < lowerTyped.size() && std::iswdigit(lowerTyped[digitEnd])) {
            ++digitEnd;
        }
        if (digitEnd == lowerTyped.size()) return true;

        std::wstring suffix = lowerTyped.substr(digitEnd);
        if (suffix == L"st" || suffix == L"nd" || suffix == L"rd" || suffix == L"th") {
            return true;
        }

        static const std::unordered_set<std::wstring> kNumericSuffixes = {
            L"am", L"pm", L"h", L"hr", L"hrs", L"m", L"min", L"mins", L"s", L"sec", L"secs",
            L"ms", L"us", L"ns", L"px", L"pt", L"em", L"rem", L"vh", L"vw",
            L"b", L"kb", L"mb", L"gb", L"tb", L"hz", L"khz", L"mhz", L"ghz",
            L"x", L"d", L"k", L"mm", L"cm", L"km", L"in", L"ft", L"yd", L"mi",
            L"mg", L"g", L"kg", L"oz", L"lb", L"lbs", L"ml", L"l", L"mph", L"kph", L"fps"
        };
        if (kNumericSuffixes.count(suffix) > 0) return true;
    }

    // Protect common file extensions, CLI tools, and modern tech/product names from false-positive corrections
    static const std::unordered_set<std::wstring> kProtectedTechTokens = {
        L"cpp", L"hpp", L"tsx", L"jsx", L"yml", L"yaml", L"toml", L"json", L"dmg", L"pkg",
        L"icns", L"dylib", L"zsh", L"bash", L"npm", L"npx", L"pnpm", L"bun", L"deno",
        L"vite", L"eslint", L"prettier", L"cmake", L"ninja", L"ctest", L"lldb", L"clang",
        L"swiftc", L"nvim", L"tmux", L"kubectl", L"docker", L"pytest", L"claude", L"gemini",
        L"openai", L"anthropic", L"vercel", L"supabase", L"prisma", L"figma", L"linear",
        L"notion", L"nextjs", L"tailwind", L"macos", L"ios", L"ipad", L"iphone", L"xcode",
        L"github", L"gitlab", L"homebrew", L"brew"
    };
    return kProtectedTechTokens.count(lowerTyped) > 0;
}

// Collapses accidental key-bounce / repeated letters (3+ identical consecutive chars) like
// "realllly" -> "really", "hellooo" -> "hello", "pleeease" -> "please", "goood" -> "good".
// Requires resulting word length >= 4 and frequency >= 50,000 so short chat interjections stay untouched.
static std::wstring tryCollapseRepeatedChars(const std::wstring& lowerTyped, const SymSpellDict& dict) {
    bool hasTriple = false;
    for (size_t i = 2; i < lowerTyped.size(); ++i) {
        if (std::iswalpha(lowerTyped[i]) &&
            lowerTyped[i] == lowerTyped[i - 1] &&
            lowerTyped[i] == lowerTyped[i - 2]) {
            hasTriple = true;
            break;
        }
    }
    if (!hasTriple) return L"";

    // Build max-2-repeat form (e.g. "realllly" -> "really", "goood" -> "good", "sooorry" -> "sorry")
    std::wstring max2;
    max2.reserve(lowerTyped.size());
    for (wchar_t c : lowerTyped) {
        if (max2.size() >= 2 && max2[max2.size() - 1] == c && max2[max2.size() - 2] == c) {
            continue;
        }
        max2.push_back(c);
    }
    if (max2.size() >= 4 && dict.hasWord(max2) && dict.getFrequency(max2) >= 50000) {
        return max2;
    }

    // Build max-1-repeat form for runs that were 3+ (keeping natural double letters that had count 2!)
    // e.g. "hellooo" -> "hello" (keeps "ll", collapses "ooo" -> "o"), "pleeease" -> "please"
    std::wstring collapseTripleTo1;
    collapseTripleTo1.reserve(lowerTyped.size());
    for (size_t i = 0; i < lowerTyped.size(); ) {
        size_t j = i + 1;
        while (j < lowerTyped.size() && lowerTyped[j] == lowerTyped[i]) ++j;
        size_t runLen = j - i;
        if (runLen >= 3) {
            collapseTripleTo1.push_back(lowerTyped[i]);
        } else {
            collapseTripleTo1.append(runLen, lowerTyped[i]);
        }
        i = j;
    }
    if (collapseTripleTo1.size() >= 4 && dict.hasWord(collapseTripleTo1) && dict.getFrequency(collapseTripleTo1) >= 50000) {
        return collapseTripleTo1;
    }

    return L"";
}

// Helper for run-together splitting: checks whether a token is either a valid dictionary word
// or a known contraction expansion (e.g. "dont" -> "don't", "im" -> "I'm").
static bool lookupSplitPart(const std::wstring& part, const SymSpellDict& dict, std::wstring& outDisplay, int64_t& outFreq) {
    if (dict.hasWord(part)) {
        outDisplay = part;
        outFreq = dict.getFrequency(part);
        return true;
    }
    auto it = kCommonExpansions.find(part);
    if (it != kCommonExpansions.end() && it->second.find(L' ') == std::wstring::npos && it->second.find(L'\'') != std::wstring::npos) {
        outDisplay = it->second;
        outFreq = 25000000; // high-confidence English contraction frequency
        return true;
    }
    return false;
}

CorrectionResult correctWord(const std::wstring& typed, const SymSpellDict& dict, const AppConfig& cfg, bool isSentenceStart, const std::wstring& prevWord) {
    CorrectionResult result;
    result.didCorrect = false;
    result.corrected = typed;

    if (typed.empty() || typed.size() > 24) return result;

    std::wstring lowerTyped = toLower(typed);
    if (isProtectedNumericOrCodeToken(typed, lowerTyped)) return result;

    for (const auto& ign : cfg.ignoreWords) {
        if (ign.size() == lowerTyped.size()) {
            bool match = true;
            for (size_t i = 0; i < ign.size(); ++i) {
                if (static_cast<wchar_t>(std::tolower(static_cast<unsigned char>(ign[i]))) != lowerTyped[i]) {
                    match = false;
                    break;
                }
            }
            if (match) return result;
        }
    }

    // Extract clean previous word for bigram context
    std::wstring cleanPrev;
    for (wchar_t c : prevWord) {
        if (std::iswalnum(c) || c == L'\'') {
            cleanPrev.push_back(std::towlower(c));
        }
    }

    // 1. Check contractions and explicit auto-cleanups
    auto expIt = kCommonExpansions.find(lowerTyped);
    if (expIt != kCommonExpansions.end()) {
        if ((lowerTyped == L"og" || lowerTyped == L"ot") && isAllUpper(typed)) {
            return result; // Preserve all-caps "OG" / "OT" acronyms
        }
        std::wstring exp = expIt->second;
        if ((cfg.sentenceCorrectionEnabled && isSentenceStart) || isCapitalized(typed) || isStickyShift(typed)) {
            if (!exp.empty()) exp[0] = std::towupper(exp[0]);
        }
        if (exp != typed) {
            result.didCorrect = true;
            result.corrected = exp;
            result.editDistance = 1;
            return result;
        }
        return result;
    }

    // 2. Check if already valid dictionary word (also repairs sticky-shift like "THis" -> "This")
    if (dict.hasWord(lowerTyped)) {
        if (isStickyShift(typed)) {
            result.didCorrect = true;
            result.corrected = lowerTyped;
            result.corrected[0] = std::towupper(result.corrected[0]);
            result.editDistance = 1;
            return result;
        }
        if (cfg.sentenceCorrectionEnabled && isSentenceStart && std::iswlower(typed[0])) {
            result.didCorrect = true;
            result.corrected = typed;
            result.corrected[0] = std::towupper(result.corrected[0]);
            result.editDistance = 0;
            return result;
        }
        result.didCorrect = false;
        result.corrected = typed;
        return result;
    }

    if (typed.size() <= 2) {
        if (cfg.sentenceCorrectionEnabled && isSentenceStart && std::iswlower(typed[0])) {
            result.didCorrect = true;
            result.corrected = typed;
            result.corrected[0] = std::towupper(result.corrected[0]);
            result.editDistance = 0;
            return result;
        }
        return result;
    }

    // 2b. Key-bounce / repeated-letter collapsing (e.g. "hellooo" -> "hello", "realllly" -> "really")
    std::wstring collapsed = tryCollapseRepeatedChars(lowerTyped, dict);
    if (!collapsed.empty()) {
        result.didCorrect = true;
        result.corrected = applyCasing(collapsed, typed);
        if (cfg.sentenceCorrectionEnabled && isSentenceStart && !result.corrected.empty()) {
            result.corrected[0] = std::towupper(result.corrected[0]);
        }
        result.editDistance = 1;
        return result;
    }

    bool isAllAlpha = true;
    for (wchar_t c : lowerTyped) {
        if (!std::iswalpha(c)) {
            isAllAlpha = false;
            break;
        }
    }

    int effectiveMaxDist = (typed.size() <= 4)
        ? std::min(1, cfg.maxDictionaryEditDistance)
        : cfg.maxDictionaryEditDistance;
    auto suggestions = dict.lookup(lowerTyped, effectiveMaxDist);

    // Wire correctionAggressiveness [0.0 = Conservative, 0.5 = Balanced, 1.0 = Aggressive]
    double aggrDelta = (0.5 - std::clamp<double>(cfg.correctionAggressiveness, 0.0, 1.0)) * 1.1;

    // Rank candidates by log frequency penalizing edit distance + typo shape + bigram context
    const Suggestion* best = nullptr;
    double bestScore = -1e9;

    for (const auto& s : suggestions) {
        if (s.distance == 0) {
            if (isStickyShift(typed)) {
                result.didCorrect = true;
                result.corrected = lowerTyped;
                result.corrected[0] = std::towupper(result.corrected[0]);
                result.editDistance = 1;
                return result;
            }
            if (cfg.sentenceCorrectionEnabled && isSentenceStart && std::iswlower(typed[0])) {
                result.didCorrect = true;
                result.corrected = typed;
                result.corrected[0] = std::towupper(result.corrected[0]);
                result.editDistance = 0;
                return result;
            }
            result.didCorrect = false;
            result.corrected = typed;
            return result;
        }
        if (s.distance > cfg.maxDictionaryEditDistance) continue;
        if (typed.size() <= 4 && s.distance > 1) continue;
        if (typed.size() <= 2 && s.distance > 1) continue;
        if (s.count <= 0) continue;

        double logCount = std::log10(static_cast<double>(s.count));

        // Confidence threshold based on distance & aggressiveness slider:
        // At default 0.5: Dist 1 requires logCount >= 4.0 (10,000+); Dist 2 requires >= 4.8 (60,000+)
        double minRequiredLogCount = ((s.distance == 1) ? 4.0 : 4.8) + aggrDelta;
        if (logCount < minRequiredLogCount) {
            continue;
        }

        // Compute character overlap bonus using a register bitmask (zero heap allocations)
        int matchingChars = 0;
        uint32_t usedMask = 0;
        const size_t termLen = std::min<size_t>(s.term.size(), 32);
        for (wchar_t tc : lowerTyped) {
            for (size_t k = 0; k < termLen; ++k) {
                if (!(usedMask & (1u << k)) && s.term[k] == tc) {
                    usedMask |= (1u << k);
                    matchingChars++;
                    break;
                }
            }
        }
        double overlapRatio = static_cast<double>(matchingChars) / std::max(lowerTyped.size(), s.term.size());
        if (s.distance > 1 && overlapRatio < 0.60) {
            continue;
        }
        double score = logCount - s.distance * 2.0 + overlapRatio * 1.5 + typoShapeBonus(lowerTyped, s.term, s.distance);

        // Context-aware bigram boost: if this candidate forms a frequent, natural bigram with the previous word
        if (!cleanPrev.empty()) {
            int64_t biFreq = dict.getBigramFrequency(cleanPrev, s.term);
            if (biFreq > 0) {
                score += std::log10(static_cast<double>(biFreq)) * 1.5;
            }
        }

        if (score > bestScore) {
            bestScore = score;
            best = &s;
        }
    }

    // 3. Check for run-together words & compound typos (including contractions like "youdont" -> "you don't")
    size_t camelCaseSplit = 0;
    bool hasCamelCase = false;
    for (size_t i = 1; i < typed.size(); ++i) {
        if (std::iswlower(typed[i - 1]) && std::iswupper(typed[i])) {
            hasCamelCase = true;
            camelCaseSplit = i;
            break;
        }
    }

    std::wstring bestSplitW1;
    std::wstring bestSplitW2;
    double bestSplitScore = -1e9;
    int bestSplitDist = 1;
    int64_t bestSplitBiFreq = 0;
    bool bestSplitIsCamel = false;

    if (cfg.splitRunTogetherWords && isAllAlpha && lowerTyped.size() >= 3) {
        for (size_t split = 1; split < lowerTyped.size(); ++split) {
            if (split == 1 && lowerTyped[0] != L'a' && lowerTyped[0] != L'i') continue;
            if (split == lowerTyped.size() - 1 && lowerTyped[split] != L'a' && lowerTyped[split] != L'i') continue;

            std::wstring w1 = lowerTyped.substr(0, split);
            std::wstring w2 = lowerTyped.substr(split);

            if (w1 == L"og") w1 = L"of";
            if (w2 == L"og") w2 = L"of";

            bool isCamelAtSplit = (hasCamelCase && split == camelCaseSplit);

            std::wstring disp1, disp2;
            int64_t c1 = 0, c2 = 0;

            // Case A: Both w1 and w2 are valid dictionary words or known contractions
            if (lookupSplitPart(w1, dict, disp1, c1) && lookupSplitPart(w2, dict, disp2, c2)) {
                int64_t biFreq = dict.getBigramFrequency(w1, w2);
                bool hasContractionPart = (disp1 != w1 || disp2 != w2);

                if (w1.size() >= 2 && c1 < 10000) continue;
                if (w2.size() >= 2 && c2 < 10000) continue;
                if (w1.size() == 1 && !isCamelAtSplit && !hasContractionPart && biFreq < 100000) continue;
                if (w2.size() == 1 && !isCamelAtSplit && !hasContractionPart && biFreq < 100000) continue;

                double splitScore = std::log10(static_cast<double>(c1)) + std::log10(static_cast<double>(c2));
                if (biFreq > 0) {
                    splitScore += std::log10(static_cast<double>(biFreq)) * 1.5;
                }
                if (isCamelAtSplit) {
                    splitScore += 6.0;
                }

                if (splitScore > bestSplitScore) {
                    bestSplitScore = splitScore;
                    bestSplitW1 = disp1;
                    bestSplitW2 = disp2;
                    bestSplitDist = 1;
                    bestSplitBiFreq = biFreq;
                    bestSplitIsCamel = isCamelAtSplit;
                }
            }
            // Case B: w1 is exact word, w2 has trailing extra letter typo (e.g. "timerighte" -> "time right")
            else if (!best && cfg.maxDictionaryEditDistance >= 2 && w1.size() >= 3 && w2.size() >= 3 && dict.hasWord(w1)) {
                int64_t freq1 = dict.getFrequency(w1);
                if (freq1 >= 10000) {
                    auto s2_list = dict.lookup(w2, 1);
                    for (const auto& s2 : s2_list) {
                        if (s2.distance == 1 && s2.count >= 50000) {
                            bool isTrailingExtra = (w2.size() > s2.term.size() && w2.substr(0, s2.term.size()) == s2.term);
                            if (isTrailingExtra) {
                                int64_t biFreq = dict.getBigramFrequency(w1, s2.term);
                                double splitScore = std::log10(static_cast<double>(freq1)) + std::log10(static_cast<double>(s2.count)) - 1.0;
                                if (biFreq > 0) {
                                    splitScore += std::log10(static_cast<double>(biFreq)) * 1.5;
                                }
                                if (splitScore > bestSplitScore) {
                                    bestSplitScore = splitScore;
                                    bestSplitW1 = w1;
                                    bestSplitW2 = s2.term;
                                    bestSplitDist = 2;
                                    bestSplitBiFreq = biFreq;
                                    bestSplitIsCamel = false;
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    bool preferSplit = false;
    if (!bestSplitW1.empty() && bestSplitDist <= cfg.maxDictionaryEditDistance) {
        if (!best) {
            preferSplit = (bestSplitScore >= 10.0);
        } else if (best->distance >= 2) {
            preferSplit = (bestSplitDist == 1 && bestSplitScore >= 12.0);
        } else if (best->distance == 1) {
            if (bestSplitIsCamel) {
                preferSplit = true;
            } else if (bestSplitBiFreq >= 500000 && bestSplitScore >= 20.0 && bestSplitW1.size() >= 2) {
                preferSplit = true;
            } else if (bestSplitW1 == L"i" && best->term == bestSplitW2 && bestSplitBiFreq >= 500000) {
                // Prevent "ithink" -> "think", "iwant" -> "want", "ihave" -> "have" from deleting the user's "I"
                preferSplit = true;
            }
        }
    }

    if (preferSplit) {
        result.didCorrect = true;
        result.editDistance = bestSplitDist;

        std::wstring c1 = bestSplitW1;
        std::wstring c2 = bestSplitW2;

        if (c1 == L"i") {
            c1 = L"I";
        } else if (isAllUpper(typed)) {
            for (auto& c : c1) c = std::towupper(c);
        } else if ((cfg.sentenceCorrectionEnabled && isSentenceStart) || isCapitalized(typed) || isStickyShift(typed)) {
            if (!c1.empty()) c1[0] = std::towupper(c1[0]);
        }

        if (c2 == L"i") {
            c2 = L"I";
        } else if (c2 == L"im") {
            c2 = L"I'm";
        } else if (c2 == L"ive") {
            c2 = L"I've";
        } else if (c2 == L"id") {
            c2 = L"I'd";
        } else if (c2 == L"ill") {
            c2 = L"I'll";
        } else if (isAllUpper(typed)) {
            for (auto& c : c2) c = std::towupper(c);
        }

        result.corrected = c1 + L" " + c2;
        return result;
    }

    if (best) {
        result.didCorrect = true;
        result.corrected = applyCasing(best->term, typed);
        if (cfg.sentenceCorrectionEnabled && isSentenceStart && !result.corrected.empty()) {
            result.corrected[0] = std::towupper(result.corrected[0]);
        }
        result.editDistance = best->distance;
        return result;
    }

    if (cfg.sentenceCorrectionEnabled && isSentenceStart && std::iswlower(typed[0])) {
        result.didCorrect = true;
        result.corrected = typed;
        result.corrected[0] = std::towupper(result.corrected[0]);
        result.editDistance = 0;
        return result;
    }

    return result;
}
