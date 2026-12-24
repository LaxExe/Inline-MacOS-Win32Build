#include "core/tier1/corrector.h"
#include "core/text/chars.h"
#include "core/text/crude_words.h"
#include <algorithm>
#include <cmath>
#include <unordered_set>

static std::wstring toLower(const std::wstring& s) {
    std::wstring res = s;
    for (auto& c : res) c = chars::toLower(c);
    return res;
}

static bool isAllUpper(const std::wstring& s) {
    if (s.size() <= 1) return false;
    bool hasAlpha = false;
    for (auto c : s) {
        if (chars::isAlpha(c)) {
            hasAlpha = true;
            if (!chars::isUpper(c)) return false;
        }
    }
    return hasAlpha;
}

static bool isCapitalized(const std::wstring& s) {
    if (s.empty()) return false;
    return chars::isUpper(s[0]);
}

// Single-leading-uppercase Title Case word like "Cofactor", "Lakshman", "Priya", "Ford"
static bool isSingleTitleCase(const std::wstring& s) {
    if (s.size() < 3 || !chars::isUpper(s[0])) return false;
    for (size_t i = 1; i < s.size(); ++i) {
        if (!chars::isLower(s[i])) return false;
    }
    return true;
}

// Detects accidental sticky-shift capitalization like "THis", "HEllo", "WOrld", "DOnt".
// Requires 2 leading uppercase letters followed by >= 2 lowercase letters (never touches "PhD", "iOS", "API").
static bool isStickyShift(const std::wstring& s) {
    if (s.size() < 4) return false;
    if (!chars::isUpper(s[0]) || !chars::isUpper(s[1])) return false;
    for (size_t i = 2; i < s.size(); ++i) {
        if (chars::isAlpha(s[i]) && !chars::isLower(s[i])) return false;
    }
    return chars::isLower(s[2]) && chars::isLower(s[3]);
}

// Detects 3-letter sticky-shift like "THe" -> "The", "ANd" -> "And", "YOu" -> "You", "FOr" -> "For".
// Never touches plural acronyms ("IDs", "PRs", "DMs", "TVs") or units ("MHz", "GHz").
static bool isStickyShift3(const std::wstring& s, const std::wstring& lowerTyped, const SymSpellDict& dict) {
    if (s.size() != 3) return false;
    if (!chars::isUpper(s[0]) || !chars::isUpper(s[1]) || !chars::isLower(s[2])) return false;
    if (s[2] == L's' || s[2] == L'z') return false;
    return dict.getFrequency(lowerTyped) >= 50000000;
}

// Detects accidental CapsLock inversion like "hELLO" -> "Hello", "tHIS" -> "This", "wORLD" -> "World".
// Requires 1 lowercase letter + >= 3 uppercase letters AND a very common English dictionary word
// (never touches "iOS", "iPad", "mRNA", "eGPU", "gRPC", "eSIM").
static bool isInvertedCapsLock(const std::wstring& s, const std::wstring& lowerTyped, const SymSpellDict& dict) {
    if (s.size() < 4) return false;
    if (!chars::isLower(s[0])) return false;
    for (size_t i = 1; i < s.size(); ++i) {
        if (!chars::isUpper(s[i])) return false;
    }
    return dict.getFrequency(lowerTyped) >= 500000;
}

static std::wstring applyCasing(const std::wstring& target, const std::wstring& original) {
    if (original.empty() || target.empty()) return target;
    if (isAllUpper(original)) {
        std::wstring res = target;
        for (auto& c : res) c = chars::toUpper(c);
        return res;
    }
    if (isStickyShift(original) || isCapitalized(original)) {
        std::wstring res = target;
        res[0] = chars::toUpper(res[0]);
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

// The next consonant of `w` at or after `i`, counting a doubled letter once. 0 at the end.
static wchar_t nextConsonant(const std::wstring& w, size_t& i) {
    while (i < w.size() && (isVowel(w[i]) || w[i] == L'y')) ++i;
    if (i >= w.size()) return 0;
    const wchar_t c = w[i];
    while (i < w.size() && w[i] == c) ++i;
    return c;
}

// People who misspell a word usually get its consonants right and its vowels or doubled letters wrong:
// "artical" / "article", "leasure" / "leisure", "comand" / "command".
static bool soundsLikeSameWord(const std::wstring& a, const std::wstring& b) {
    if (a.size() < 5 || a.front() != b.front()) return false;
    size_t i = 0, j = 0;
    for (;;) {
        const wchar_t x = nextConsonant(a, i), y = nextConsonant(b, j);
        if (x != y) return false;
        if (x == 0) return true;
    }
}

// The same word with a letter doubled that should not be, or the other way round: "allready", "unusuall", "whereever".
static bool differsOnlyInDoubledLetters(const std::wstring& a, const std::wstring& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i] != b[j]) return false;
        const wchar_t c = a[i];
        while (i < a.size() && a[i] == c) ++i;
        while (j < b.size() && b[j] == c) ++j;
    }
    return i == a.size() && j == b.size();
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
    // Pronoun & apostrophe contractions (including lowercase i'm / i've / i'll / i'd & misplaced apostrophes)
    {L"i", L"I"},
    {L"im", L"I'm"},
    {L"i'm", L"I'm"},
    {L"ive", L"I've"},
    {L"i've", L"I've"},
    {L"iv'e", L"I've"},
    {L"id", L"I'd"},
    {L"i'd", L"I'd"},
    {L"ill", L"I'll"},
    {L"i'll", L"I'll"},
    {L"dont", L"don't"},
    {L"do'nt", L"don't"},
    {L"dont't", L"don't"},
    {L"dnot", L"don't"},
    {L"cant", L"can't"},
    {L"ca'nt", L"can't"},
    {L"cant't", L"can't"},
    {L"cnat", L"can't"},
    {L"wont", L"won't"},
    {L"wo'nt", L"won't"},
    {L"wont't", L"won't"},
    {L"didnt", L"didn't"},
    {L"did'nt", L"didn't"},
    {L"didint", L"didn't"},
    {L"didtn", L"didn't"},
    {L"doesnt", L"doesn't"},
    {L"does'nt", L"doesn't"},
    {L"dosent", L"doesn't"},
    {L"doesint", L"doesn't"},
    {L"doenst", L"doesn't"},
    {L"isnt", L"isn't"},
    {L"is'nt", L"isn't"},
    {L"isint", L"isn't"},
    {L"arent", L"aren't"},
    {L"are'nt", L"aren't"},
    {L"wasnt", L"wasn't"},
    {L"was'nt", L"wasn't"},
    {L"wasint", L"wasn't"},
    {L"werent", L"weren't"},
    {L"were'nt", L"weren't"},
    {L"hasnt", L"hasn't"},
    {L"has'nt", L"hasn't"},
    {L"havent", L"haven't"},
    {L"have'nt", L"haven't"},
    {L"havnt", L"haven't"},
    {L"hadnt", L"hadn't"},
    {L"had'nt", L"hadn't"},
    {L"couldnt", L"couldn't"},
    {L"could'nt", L"couldn't"},
    {L"couldint", L"couldn't"},
    {L"coudlnt", L"couldn't"},
    {L"shouldnt", L"shouldn't"},
    {L"should'nt", L"shouldn't"},
    {L"shouldint", L"shouldn't"},
    {L"shoudlnt", L"shouldn't"},
    {L"wouldnt", L"wouldn't"},
    {L"would'nt", L"wouldn't"},
    {L"wouldint", L"wouldn't"},
    {L"woudlnt", L"wouldn't"},
    {L"theyre", L"they're"},
    {L"theyr'e", L"they're"},
    {L"youre", L"you're"},
    {L"your'e", L"you're"},
    {L"wer'e", L"we're"},
    {L"weve", L"we've"},
    {L"wev'e", L"we've"},
    {L"theyve", L"they've"},
    {L"theyv'e", L"they've"},
    {L"youve", L"you've"},
    {L"youv'e", L"you've"},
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
    {L"infront", L"in front"},
    {L"kindof", L"kind of"},
    {L"sortof", L"sort of"},
    {L"outof", L"out of"},
    {L"dueto", L"due to"},
    {L"upto", L"up to"},
    {L"donot", L"do not"},
    {L"dontknow", L"don't know"},
    {L"idont", L"I don't"},
    {L"icant", L"I can't"},
    {L"iwont", L"I won't"},
    {L"ididnt", L"I didn't"},
    {L"imnot", L"I'm not"},
    {L"iam", L"I am"},
    {L"iknow", L"I know"},
    {L"ineed", L"I need"},
    {L"iwas", L"I was"},
    {L"iwill", L"I will"},
    {L"iwould", L"I would"},
    {L"icould", L"I could"},
    {L"ishould", L"I should"},
    {L"youknow", L"you know"},
    {L"giveme", L"give me"},
    {L"tellme", L"tell me"},
    {L"showme", L"show me"},
    {L"tryingto", L"trying to"},
    {L"ableto", L"able to"},
    {L"usedto", L"used to"},
    {L"supposedto", L"supposed to"},
    {L"howare", L"how are"},
    {L"whatis", L"what is"},
    {L"thatis", L"that is"},
    {L"thereis", L"there is"},
    {L"hereis", L"here is"},
    {L"goodmorning", L"good morning"},
    {L"goodnight", L"good night"},
    {L"highschool", L"high school"},
    {L"rightnow", L"right now"},
    {L"sothat", L"so that"},
    {L"aslong", L"as long"},
    {L"asfar", L"as far"},
    {L"assoon", L"as soon"},
    {L"evenif", L"even if"},
    {L"eventhough", L"even though"},

    // Day, month, and state/province typos -> automatically capitalized
    {L"modnay", L"Monday"},
    {L"monda", L"Monday"},
    {L"tuesady", L"Tuesday"},
    {L"tuedsay", L"Tuesday"},
    {L"tuesay", L"Tuesday"},
    {L"wednsday", L"Wednesday"},
    {L"wendesday", L"Wednesday"},
    {L"wensday", L"Wednesday"},
    {L"wednesay", L"Wednesday"},
    {L"thrusday", L"Thursday"},
    {L"thurday", L"Thursday"},
    {L"thursady", L"Thursday"},
    {L"fridy", L"Friday"},
    {L"firday", L"Friday"},
    {L"firdya", L"Friday"},
    {L"satruday", L"Saturday"},
    {L"satuday", L"Saturday"},
    {L"saterday", L"Saturday"},
    {L"sudnay", L"Sunday"},
    {L"sundya", L"Sunday"},
    {L"janurary", L"January"},
    {L"janary", L"January"},
    {L"feburary", L"February"},
    {L"febuary", L"February"},
    {L"setpember", L"September"},
    {L"septmeber", L"September"},
    {L"ocotber", L"October"},
    {L"octboer", L"October"},
    {L"novmeber", L"November"},
    {L"decmeber", L"December"},
    {L"califronia", L"California"},
    {L"califorina", L"California"},
    {L"massachusets", L"Massachusetts"},
    {L"massachusettes", L"Massachusetts"},
    {L"pennslvania", L"Pennsylvania"},
    {L"pensylvania", L"Pennsylvania"},
    {L"conneticut", L"Connecticut"},
    {L"missisipi", L"Mississippi"},
    {L"missisippi", L"Mississippi"},
    {L"tenessee", L"Tennessee"},
    {L"tennesee", L"Tennessee"},
    {L"minnisota", L"Minnesota"},
    {L"ontairo", L"Ontario"},
    {L"saskachewan", L"Saskatchewan"},

    // High-frequency short slips & classic misspellings
    {L"fo", L"of"},
    {L"og", L"of"},
    {L"ot", L"to"},
    // Misspellings whose nearest dictionary word is a different word
    {L"defiantely", L"definitely"},
    {L"develope", L"develop"},
    {L"probly", L"probably"},
    {L"practicle", L"practical"},
    {L"persue", L"pursue"},
    {L"sieze", L"seize"},
    {L"beign", L"being"},
    {L"itme", L"item"},
    {L"kwno", L"know"},
    {L"weher", L"where"},
    {L"promiss", L"promise"},
    {L"promisse", L"promise"},
    {L"choise", L"choice"},
    {L"notise", L"notice"},
    {L"complety", L"completely"},
    {L"eigth", L"eighth"},
    {L"leasure", L"leisure"},
    {L"lieing", L"lying"},
    {L"prepair", L"prepare"},
    {L"repeate", L"repeat"},
    {L"competion", L"competition"},
    {L"nessecary", L"necessary"},
    {L"manuever", L"maneuver"},
    {L"alow", L"allow"},
    {L"prufe", L"proof"},
    {L"fiter", L"filter"},
    {L"teh", L"the"},
    {L"hte", L"the"},
    {L"het", L"the"},
    {L"th", L"the"},
    {L"tge", L"the"},
    {L"yhe", L"the"},
    {L"ths", L"this"},
    {L"thsi", L"this"},
    {L"tihs", L"this"},
    {L"adn", L"and"},
    {L"taht", L"that"},
    {L"thta", L"that"},
    {L"waht", L"what"},
    {L"whta", L"what"},
    {L"wiht", L"with"},
    {L"wtih", L"with"},
    {L"jsut", L"just"},
    {L"yuo", L"you"},
    {L"ahve", L"have"},
    {L"hvae", L"have"},
    {L"tehy", L"they"},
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
    {L"necesary", L"necessary"},
    {L"permision", L"permission"},
    {L"troble", L"trouble"},
    {L"imediatly", L"immediately"},
    {L"immediatly", L"immediately"},
    {L"completly", L"completely"},
    {L"unfortunatly", L"unfortunately"},
    {L"fortunatly", L"fortunately"},
    {L"absolutly", L"absolutely"},
    {L"accuratly", L"accurately"},
    {L"approximatly", L"approximately"},
    {L"extremly", L"extremely"},
    {L"sincerly", L"sincerely"},
    {L"definately", L"definitely"},
    {L"definatly", L"definitely"},
    {L"defintely", L"definitely"},
    {L"definitly", L"definitely"},
    {L"recieve", L"receive"},
    {L"recieved", L"received"},
    {L"recieving", L"receiving"},
    {L"beleive", L"believe"},
    {L"beleived", L"believed"},
    {L"beleiving", L"believing"},
    {L"acheive", L"achieve"},
    {L"acheived", L"achieved"},
    {L"seperate", L"separate"},
    {L"seperated", L"separated"},
    {L"seperately", L"separately"},
    {L"tommorow", L"tomorrow"},
    {L"tomorow", L"tomorrow"},
    {L"tommorrow", L"tomorrow"},
    {L"enviroment", L"environment"},
    {L"enviornment", L"environment"},
    {L"goverment", L"government"},
    {L"governement", L"government"},
    {L"developement", L"development"},
    {L"managment", L"management"},
    {L"knowlege", L"knowledge"},
    {L"maintenence", L"maintenance"},
    {L"maintainance", L"maintenance"},
    {L"persistant", L"persistent"},
    {L"priviledge", L"privilege"},
    {L"recomend", L"recommend"},
    {L"reccommend", L"recommend"},
    {L"relevent", L"relevant"},
    {L"independant", L"independent"},
    {L"existance", L"existence"},
    {L"experiance", L"experience"},
    {L"sucessful", L"successful"},
    {L"succesful", L"successful"},
    {L"successfull", L"successful"},
    {L"truely", L"truly"},
    {L"usefull", L"useful"},
    {L"carefull", L"careful"},
    {L"helpfull", L"helpful"},
    {L"gratefull", L"grateful"},
    {L"beautifull", L"beautiful"},
    {L"wonderfull", L"wonderful"},
    {L"powerfull", L"powerful"},
    {L"wierd", L"weird"},
    {L"freind", L"friend"},
    {L"freinds", L"friends"},
    {L"thier", L"their"},
    {L"untill", L"until"},
    {L"becuase", L"because"},
    {L"beacuse", L"because"},
    {L"becasue", L"because"},
    {L"woudl", L"would"},
    {L"shoudl", L"should"},
    {L"coudl", L"could"},
    {L"occured", L"occurred"},
    {L"occuring", L"occurring"},
    {L"occurrance", L"occurrence"},
    {L"accomodate", L"accommodate"},
    {L"commited", L"committed"},
    {L"refered", L"referred"},
    {L"prefered", L"preferred"},
    {L"begining", L"beginning"},
    {L"writting", L"writing"},
    {L"comming", L"coming"},
    {L"makeing", L"making"},
    {L"takeing", L"taking"},
    {L"haveing", L"having"},
    {L"useing", L"using"},
    {L"probaly", L"probably"},
    {L"probbaly", L"probably"},
    {L"probaby", L"probably"},
    {L"basicly", L"basically"},
    {L"basicaly", L"basically"},
    {L"actualy", L"actually"},
    {L"usualy", L"usually"},
    {L"finaly", L"finally"},
    {L"generaly", L"generally"},
    {L"normaly", L"normally"},
    {L"especialy", L"especially"},
    {L"specificaly", L"specifically"},
    {L"originaly", L"originally"},
    {L"officialy", L"officially"},
    {L"eventualy", L"eventually"},
    {L"diferent", L"different"},
    {L"diffrent", L"different"},
    {L"differnt", L"different"},
    {L"importnat", L"important"},
    {L"improtant", L"important"},
    {L"intresting", L"interesting"},
    {L"intersting", L"interesting"},
    {L"bussiness", L"business"},
    {L"buisness", L"business"},
    {L"calender", L"calendar"},
    {L"colleage", L"colleague"},
    {L"collegue", L"colleague"},
    {L"commitee", L"committee"},
    {L"comittee", L"committee"},
    {L"concious", L"conscious"},
    {L"consistant", L"consistent"},
    {L"disapoint", L"disappoint"},
    {L"dissapoint", L"disappoint"},
    {L"embarass", L"embarrass"},
    {L"exagerate", L"exaggerate"},
    {L"familar", L"familiar"},
    {L"foriegn", L"foreign"},
    {L"gaurantee", L"guarantee"},
    {L"guaruntee", L"guarantee"},
    {L"guarentee", L"guarantee"},
    {L"harrass", L"harass"},
    {L"hieght", L"height"},
    {L"interupt", L"interrupt"},
    {L"libary", L"library"},
    {L"lisence", L"license"},
    {L"mispell", L"misspell"},
    {L"mispelled", L"misspelled"},
    {L"noticable", L"noticeable"},
    {L"occassion", L"occasion"},
    {L"peice", L"piece"},
    {L"percieve", L"perceive"},
    {L"posession", L"possession"},
    {L"possesion", L"possession"},
    {L"profesional", L"professional"},
    {L"proffesional", L"professional"},
    {L"pronounciation", L"pronunciation"},
    {L"questionaire", L"questionnaire"},
    {L"reciept", L"receipt"},
    {L"rediculous", L"ridiculous"},
    {L"referance", L"reference"},
    {L"rember", L"remember"},
    {L"remeber", L"remember"},
    {L"restaraunt", L"restaurant"},
    {L"resturant", L"restaurant"},
    {L"rythm", L"rhythm"},
    {L"schedual", L"schedule"},
    {L"scedule", L"schedule"},
    {L"sentance", L"sentence"},
    {L"similiar", L"similar"},
    {L"strenght", L"strength"},
    {L"studing", L"studying"},
    {L"suprise", L"surprise"},
    {L"surprize", L"surprise"},
    {L"temperture", L"temperature"},
    {L"temprature", L"temperature"},
    {L"threshhold", L"threshold"},
    {L"tounge", L"tongue"},
    {L"transfered", L"transferred"},
    {L"vacume", L"vacuum"},
    {L"vaccum", L"vacuum"},
    {L"vehical", L"vehicle"},
    {L"visable", L"visible"},
    {L"wether", L"whether"},
    {L"wich", L"which"},
    {L"whcih", L"which"},
    {L"tehre", L"there"},
    {L"htere", L"there"},
    {L"whre", L"where"},
    {L"wehre", L"where"},
    {L"wehn", L"when"},
    {L"befeore", L"before"},
    {L"befroe", L"before"},
    {L"afetr", L"after"},
    {L"atfer", L"after"},
    {L"alwyas", L"always"},
    {L"awlays", L"always"},
    {L"nevre", L"never"},
    {L"agina", L"again"},
    {L"agian", L"again"},
    {L"autp", L"auto"},
    {L"autpcrreccts", L"autocorrects"}
};

// Context guards for ambiguous short contractions
static bool isIdNounContext(const std::wstring& cleanPrev) {
    if (cleanPrev.empty()) return false;
    static const std::unordered_set<std::wstring> kIdPrev = {
        L"the", L"a", L"an", L"my", L"your", L"his", L"her", L"our", L"their",
        L"this", L"that", L"each", L"every", L"any", L"no", L"valid", L"invalid",
        L"unique", L"new", L"old", L"same", L"wrong", L"user", L"account", L"order",
        L"student", L"employee", L"member", L"session", L"request", L"transaction",
        L"payment", L"client", L"device", L"bundle", L"app", L"apple", L"face",
        L"touch", L"caller", L"photo", L"government", L"state", L"national", L"tax",
        L"voter", L"driver", L"team", L"project", L"org", L"workspace", L"chat",
        L"message", L"thread", L"post", L"comment", L"item", L"product", L"sku",
        L"ticket", L"issue", L"case", L"job", L"task", L"run", L"build", L"commit",
        L"file", L"doc", L"document", L"record", L"row", L"node", L"object",
        L"entity", L"key", L"by", L"with", L"for", L"of", L"on", L"from", L"to",
        L"in", L"into", L"as", L"per", L"via", L"id", L"process", L"thread", L"group",
        L"channel", L"customer", L"merchant", L"invoice", L"tracking", L"booking"
    };
    return kIdPrev.count(cleanPrev) > 0;
}

static bool isIllAdjectiveContext(const std::wstring& cleanPrev) {
    if (cleanPrev.empty()) return false;
    static const std::unordered_set<std::wstring> kIllPrev = {
        L"am", L"is", L"are", L"was", L"were", L"be", L"been", L"being",
        L"feel", L"feels", L"feeling", L"felt", L"get", L"gets", L"getting", L"got",
        L"fall", L"fell", L"look", L"looks", L"looking", L"seem", L"seems",
        L"became", L"become", L"very", L"quite", L"too", L"so", L"really",
        L"seriously", L"terminally", L"critically", L"mentally", L"physically",
        L"chronically", L"gravely", L"severely", L"suddenly", L"slightly", L"mildly",
        L"an", L"the", L"my", L"his", L"her", L"their", L"no", L"any"
    };
    return kIllPrev.count(cleanPrev) > 0;
}

static bool isThirdPersonLetsContext(const std::wstring& cleanPrev) {
    if (cleanPrev.empty()) return false;
    static const std::unordered_set<std::wstring> kThirdPersonPrev = {
        L"he", L"she", L"it", L"this", L"that", L"which", L"who", L"what",
        L"one", L"someone", L"somebody", L"everyone", L"everybody", L"anyone",
        L"anybody", L"nobody", L"nothing", L"everything", L"inline", L"macos",
        L"ios", L"app", L"tool", L"system", L"engine", L"feature", L"mode",
        L"option", L"setting", L"button", L"shortcut", L"flag", L"script",
        L"plugin", L"extension", L"api", L"sdk", L"cli", L"browser", L"editor",
        L"slack", L"github", L"chrome", L"safari", L"xcode", L"never", L"always",
        L"also", L"just", L"still", L"only", L"even", L"easily", L"automatically"
    };
    return kThirdPersonPrev.count(cleanPrev) > 0;
}

// Auto-capitalizes unambiguous days of the week, months, US states, Canadian provinces/territories,
// countries, continents, major global cities, languages/nationalities, and holidays.
static bool shouldAutoCapitalizeProperNoun(const std::wstring& lowerWord, const std::wstring& cleanPrev) {
    static const std::unordered_set<std::wstring> kAlwaysCapitalized = {
        // Days of the week (+ plurals)
        L"monday", L"tuesday", L"wednesday", L"thursday", L"friday", L"saturday", L"sunday",
        L"mondays", L"tuesdays", L"wednesdays", L"thursdays", L"fridays", L"saturdays", L"sundays",

        // Unambiguous months (excluding ambiguous "may" and "march", handled by context below)
        L"january", L"february", L"april", L"june", L"july", L"august",
        L"september", L"october", L"november", L"december",

        // US States (single-word + unambiguous second-word state names)
        L"alabama", L"alaska", L"arizona", L"arkansas", L"california", L"colorado",
        L"connecticut", L"delaware", L"florida", L"georgia", L"hawaii", L"idaho",
        L"illinois", L"indiana", L"iowa", L"kansas", L"kentucky", L"louisiana",
        L"maine", L"maryland", L"massachusetts", L"michigan", L"minnesota",
        L"mississippi", L"missouri", L"montana", L"nebraska", L"nevada",
        L"ohio", L"oklahoma", L"oregon", L"pennsylvania", L"tennessee", L"texas",
        L"utah", L"vermont", L"virginia", L"washington", L"wisconsin", L"wyoming",
        L"york", L"hampshire", L"carolina", L"dakota",

        // Canadian Provinces & Territories
        L"ontario", L"quebec", L"alberta", L"manitoba", L"saskatchewan",
        L"newfoundland", L"labrador", L"yukon", L"nunavut", L"columbia",
        L"scotia", L"brunswick",

        // Continents & Unambiguous Countries (deliberately excludes "china", "turkey", "jordan", "chile")
        L"africa", L"antarctica", L"asia", L"australia", L"europe",
        L"canada", L"america", L"mexico", L"england", L"scotland", L"ireland", L"wales",
        L"france", L"germany", L"italy", L"spain", L"portugal", L"brazil", L"argentina",
        L"colombia", L"peru", L"india", L"japan", L"korea", L"vietnam", L"thailand",
        L"indonesia", L"philippines", L"malaysia", L"singapore", L"taiwan", L"russia",
        L"ukraine", L"poland", L"sweden", L"norway", L"denmark", L"finland",
        L"netherlands", L"belgium", L"switzerland", L"austria", L"greece", L"egypt",
        L"nigeria", L"kenya", L"israel", L"pakistan", L"bangladesh",

        // Major Global & North American Cities (unambiguous)
        L"toronto", L"vancouver", L"montreal", L"ottawa", L"calgary", L"edmonton",
        L"waterloo", L"mississauga", L"brampton", L"markham", L"winnipeg", L"halifax",
        L"london", L"paris", L"berlin", L"munich", L"zurich", L"amsterdam", L"madrid",
        L"barcelona", L"rome", L"milan", L"tokyo", L"osaka", L"kyoto", L"seoul",
        L"beijing", L"shanghai", L"shenzhen", L"mumbai", L"delhi", L"bangalore",
        L"bengaluru", L"hyderabad", L"chennai", L"kolkata", L"pune", L"dubai",
        L"sydney", L"melbourne", L"chicago", L"seattle", L"boston", L"miami",
        L"atlanta", L"dallas", L"houston", L"austin", L"denver", L"detroit",
        L"philadelphia", L"minneapolis", L"portland", L"manhattan", L"brooklyn",
        L"francisco", L"angeles", L"vegas", L"diego", L"jose", L"orleans",

        // Unambiguous Languages & Nationalities (excludes "polish")
        L"english", L"french", L"spanish", L"german", L"italian", L"portuguese",
        L"russian", L"japanese", L"korean", L"mandarin", L"cantonese", L"hindi",
        L"tamil", L"telugu", L"punjabi", L"arabic", L"hebrew", L"swedish",
        L"norwegian", L"danish", L"finnish", L"dutch", L"vietnamese",
        L"canadian", L"american", L"british", L"australian", L"indian",
        L"mexican", L"european", L"asian", L"african",

        // Major Holidays
        L"christmas", L"thanksgiving", L"halloween", L"easter",
        L"diwali", L"hanukkah", L"ramadan", L"kwanzaa"
    };

    if (kAlwaysCapitalized.count(lowerWord) > 0) {
        return true;
    }

    // Context-sensitive 2-word state/province names ("new jersey", "rhode island", "prince edward")
    if (lowerWord == L"jersey" && cleanPrev == L"new") return true;
    if (lowerWord == L"island" && (cleanPrev == L"rhode" || cleanPrev == L"edward")) return true;
    if (lowerWord == L"edward" && cleanPrev == L"prince") return true;
    if (lowerWord == L"zealand" && cleanPrev == L"new") return true;

    // Context-sensitive months "may" and "march" (never triggers after "i may", "this may", "to march")
    if (lowerWord == L"may" || lowerWord == L"march") {
        static const std::unordered_set<std::wstring> kMonthContextPrev = {
            L"in", L"during", L"since", L"until", L"before", L"after",
            L"last", L"next", L"early", L"late", L"mid", L"by", L"every"
        };
        if (kMonthContextPrev.count(cleanPrev) > 0) return true;
        if (lowerWord == L"march" && cleanPrev == L"on") return true;
        // Day-of-month number before month (e.g. "15 may", "4 march")
        if (!cleanPrev.empty() && cleanPrev.size() <= 2) {
            bool allDigits = true;
            for (wchar_t c : cleanPrev) {
                if (!chars::isDigit(c)) { allDigits = false; break; }
            }
            if (allDigits) {
                int dayNum = 0;
                for (wchar_t c : cleanPrev) dayNum = dayNum * 10 + (c - L'0');
                if (dayNum >= 1 && dayNum <= 31) return true;
            }
        }
    }

    return false;
}

static bool isDomainRootOrFilename(const std::wstring& lowerTyped) {
    static const std::unordered_set<std::wstring> kDomainRoots = {
        L"www", L"http", L"https", L"ftp", L"localhost",
        L"gmail", L"yahoo", L"outlook", L"hotmail", L"icloud", L"protonmail", L"proton",
        L"github", L"gitlab", L"bitbucket", L"google", L"apple", L"youtube", L"youtu",
        L"vercel", L"netlify", L"openai", L"anthropic", L"claude", L"amazon", L"microsoft",
        L"netflix", L"spotify", L"reddit", L"wikipedia", L"slack", L"discord", L"notion",
        L"linear", L"figma", L"stripe", L"shopify", L"cloudflare", L"dropbox", L"zoom",
        L"linkedin", L"instagram", L"facebook", L"tiktok", L"twitter", L"substack",
        L"bmo", L"rbc", L"cibc", L"td", L"scotiabank", L"ibm", L"ford", L"cofactor",
        L"index", L"main", L"app", L"config", L"package", L"readme", L"docs", L"src",
        L"assets", L"build", L"dist", L"core", L"gui", L"platform", L"test", L"tests",
        L"demo", L"style", L"styles", L"script", L"server", L"client", L"utils", L"helper"
    };
    return kDomainRoots.count(lowerTyped) > 0;
}

static bool isProtectedNumericOrCodeToken(const std::wstring& typed, const std::wstring& lowerTyped) {
    if (lowerTyped.empty()) return false;

    // Protect hex literals (0x...), leading flags (-v, --help), and symbol-bearing tokens (_, @, #, $, ~, /, \)
    if (lowerTyped.size() >= 3 && lowerTyped[0] == L'0' && lowerTyped[1] == L'x') {
        bool allHex = true;
        for (size_t i = 2; i < lowerTyped.size(); ++i) {
            if (!chars::isHexDigit(lowerTyped[i])) { allHex = false; break; }
        }
        if (allHex) return true;
    }
    if (typed[0] == L'-') return true;
    for (wchar_t c : typed) {
        if (c == L'_' || c == L'@' || c == L'#' || c == L'$' || c == L'~' || c == L'/' || c == L'\\') {
            return true;
        }
    }

    // Protect tokens starting with digits: pure numbers, ordinals (1st, 2nd, 3rd, 4th, 21st),
    // and common numeric units/times/resolutions (5pm, 10am, 24h, 10px, 100ms, 16gb, 3d, 4k, 5g, 1080p, 401k, 2fa)
    if (chars::isDigit(lowerTyped[0])) {
        size_t digitEnd = 0;
        while (digitEnd < lowerTyped.size() && chars::isDigit(lowerTyped[digitEnd])) {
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
            L"x", L"d", L"k", L"g", L"p", L"fa", L"mm", L"cm", L"km", L"in", L"ft", L"yd", L"mi",
            L"mg", L"kg", L"oz", L"lb", L"lbs", L"ml", L"l", L"mph", L"kph", L"fps"
        };
        if (kNumericSuffixes.count(suffix) > 0) return true;
    }

    // Smart Alphanumeric & Tech-Version Guard:
    // Protect tokens with digits in the middle (b2b, k8s, i18n, a11y, h2o, co2, win32),
    // short alphanumeric tokens (m4, q1, v2, s3, ec2, mp4, es6, qt6, gpt4, utf8, web3),
    // tokens ending in 2+ digits (sha256, base64, arm64, cpp20, ios18, macos15, node20),
    // and numbered tech/label tokens (step1, tier1, llama3, http2, oauth2, room4).
    // Still allows stray single trailing digit on normal words like "this9" -> "this".
    bool hasDigit = false;
    bool hasAlpha = false;
    size_t firstDigitIdx = std::wstring::npos;
    size_t trailingDigits = 0;
    for (size_t i = 0; i < lowerTyped.size(); ++i) {
        if (chars::isDigit(lowerTyped[i])) {
            hasDigit = true;
            if (firstDigitIdx == std::wstring::npos) firstDigitIdx = i;
        } else if (chars::isAlpha(lowerTyped[i])) {
            hasAlpha = true;
        }
    }
    if (hasDigit && hasAlpha) {
        size_t i = lowerTyped.size();
        while (i > 0 && chars::isDigit(lowerTyped[i - 1])) {
            ++trailingDigits;
            --i;
        }
        // Digit inside the word (followed by letters) -> always protect (b2b, k8s, i18n, h2o, mp3s)
        if (firstDigitIdx < lowerTyped.size() - trailingDigits) return true;
        // Short alphanumeric (len <= 4) or 2+ trailing digits -> always protect (m4, q1, gpt4, utf8, sha256, arm64)
        if (lowerTyped.size() <= 4 || trailingDigits >= 2) return true;

        std::wstring alphaPrefix = lowerTyped.substr(0, lowerTyped.size() - trailingDigits);
        static const std::unordered_set<std::wstring> kNumberedLabelPrefixes = {
            L"gpt", L"llama", L"claude", L"gemini", L"qwen", L"phi", L"gemma", L"mistral",
            L"http", L"oauth", L"node", L"utf", L"sha", L"win", L"arm", L"ios", L"macos",
            L"swift", L"python", L"react", L"vue", L"next", L"vite", L"cuda", L"mlx",
            L"room", L"step", L"part", L"tier", L"level", L"stage", L"phase", L"item",
            L"page", L"line", L"port", L"test", L"user", L"team", L"unit", L"week",
            L"day", L"year", L"chap", L"fig", L"box", L"slot", L"core", L"gen", L"ver",
            L"plan", L"term", L"round", L"track", L"slide", L"deck"
        };
        if (kNumberedLabelPrefixes.count(alphaPrefix) > 0) return true;
    }

    return false;
}

static bool isProtectedEntityOrShorthand(const std::wstring& lowerTyped) {
    static const std::unordered_set<std::wstring> kProtected = {
        // File extensions, CLI tools, dev stack & OS terms
        L"cpp", L"hpp", L"tsx", L"jsx", L"yml", L"yaml", L"toml", L"json", L"jsonl", L"dmg", L"pkg",
        L"icns", L"dylib", L"zsh", L"bash", L"npm", L"npx", L"pnpm", L"bun", L"deno", L"pip", L"uv",
        L"vite", L"eslint", L"prettier", L"cmake", L"ninja", L"ctest", L"lldb", L"clang",
        L"swiftc", L"nvim", L"tmux", L"kubectl", L"docker", L"dockerfile", L"makefile", L"pytest",
        L"xcode", L"homebrew", L"brew", L"venv", L"conda", L"cargo", L"rustup", L"rustc", L"golang",
        L"gofmt", L"helm", L"terraform", L"ansible", L"nginx", L"caddy", L"sqlite", L"postgres",
        L"postgresql", L"psql", L"mysql", L"mongodb", L"redis", L"graphql", L"trpc", L"grpc",
        L"protobuf", L"regex", L"stdin", L"stdout", L"stderr", L"errno", L"nullptr", L"malloc",
        L"sizeof", L"typedef", L"constexpr", L"typename", L"impl", L"mut", L"usize", L"isize", L"elif",
        L"svg", L"png", L"jpg", L"jpeg", L"webp", L"avif", L"gif", L"mov", L"mkv", L"wav", L"flac",
        L"pdf", L"docx", L"xlsx", L"pptx", L"tgz", L"ipa", L"apk", L"exe", L"msi", L"deb", L"rpm",
        L"wasm", L"readme", L"changelog", L"gitignore", L"dotenv", L"localhost", L"www", L"edu",
        L"http", L"https", L"wss", L"tcp", L"udp", L"tls", L"ssl", L"ssh", L"dns", L"cdn", L"vpn",
        L"wifi", L"ble", L"nfc", L"lte", L"hdmi", L"nvme", L"vram", L"npu", L"tpu", L"gpus", L"cpus",
        L"cuda", L"mps", L"mlx", L"mcp", L"onnx", L"gguf", L"lora", L"qlora", L"rlhf", L"llms", L"vlm",
        L"authn", L"authz", L"jwt", L"oauth", L"sso", L"mfa", L"totp", L"apis", L"sdks", L"clis", L"tui",
        L"repos", L"envs", L"deps", L"devs", L"prod", L"infra", L"async", L"devops", L"mlops", L"defi",
        L"latex", L"bibtex", L"opencv", L"opengl", L"webgl", L"webgpu", L"webrtc", L"webassembly",
        L"typescript", L"javascript", L"pytorch", L"tensorflow", L"numpy", L"scipy", L"fastapi",
        L"nextjs", L"nodejs", L"vuejs", L"reactjs", L"tailwind", L"tailwindcss",

        // Major companies, banks, startups, automakers, consumer & tech brands
        L"ibm", L"bmo", L"rbc", L"cibc", L"td", L"scotiabank", L"desjardins", L"tangerine",
        L"wealthsimple", L"questrade", L"jpmorgan", L"jpmc", L"citibank", L"goldman", L"fidelity",
        L"vanguard", L"blackrock", L"schwab", L"amex", L"hsbc", L"mastercard", L"paypal", L"venmo",
        L"zelle", L"interac", L"revolut", L"robinhood", L"coinbase", L"sofi", L"chime", L"plaid",
        L"adyen", L"klarna", L"cofactor", L"ford", L"nvidia", L"nvda", L"aapl", L"msft", L"goog",
        L"googl", L"amzn", L"tsla", L"pltr", L"amd", L"intel", L"qualcomm", L"broadcom", L"tsmc",
        L"asml", L"openai", L"anthropic", L"deepmind", L"claude", L"gemini", L"perplexity", L"mistral",
        L"cohere", L"huggingface", L"databricks", L"snowflake", L"palantir", L"cloudflare", L"vercel",
        L"netlify", L"supabase", L"neon", L"upstash", L"planetscale", L"datadog", L"sentry", L"posthog",
        L"amplitude", L"mixpanel", L"twilio", L"sendgrid", L"resend", L"stripe", L"shopify", L"instacart",
        L"doordash", L"uber", L"lyft", L"airbnb", L"expedia", L"figma", L"framer", L"webflow", L"canva",
        L"miro", L"notion", L"obsidian", L"linear", L"jira", L"confluence", L"atlassian", L"asana",
        L"trello", L"clickup", L"airtable", L"coda", L"slack", L"discord", L"telegram", L"whatsapp",
        L"zoom", L"loom", L"calendly", L"docusign", L"hubspot", L"salesforce", L"zendesk", L"intercom",
        L"mailchimp", L"klaviyo", L"workday", L"servicenow", L"sap", L"oracle", L"cisco", L"vmware",
        L"redhat", L"jetbrains", L"github", L"gitlab", L"bitbucket", L"replit", L"cursor", L"windsurf",
        L"lovable", L"antigravity", L"swiftui", L"appkit", L"uikit", L"coregraphics", L"testflight",
        L"appstore", L"icloud", L"imessage", L"facetime", L"airdrop", L"airplay", L"carplay", L"homekit",
        L"siri", L"macbook", L"imac", L"airpods", L"homepod", L"visionpro", L"macos", L"ios", L"ipados",
        L"watchos", L"tvos", L"visionos", L"ipad", L"iphone", L"gmail", L"gdocs", L"gsheets", L"gslides",
        L"gdrive", L"gcal", L"youtube", L"youtu", L"chromebook", L"android", L"pixel", L"waymo", L"fitbit",
        L"linkedin", L"onedrive", L"sharepoint", L"powerpoint", L"onenote", L"outlook", L"hotmail",
        L"protonmail", L"azure", L"xbox", L"minecraft", L"chatgpt", L"copilot", L"grok", L"xai", L"tiktok",
        L"instagram", L"facebook", L"snapchat", L"pinterest", L"reddit", L"substack", L"patreon", L"twitch",
        L"spotify", L"soundcloud", L"netflix", L"hulu", L"disney", L"peacock", L"paramount", L"crunchyroll",
        L"steam", L"playstation", L"nintendo", L"roblox", L"epicgames", L"ebay", L"autocad", L"solidworks",
        L"matlab", L"simulink", L"toyota", L"honda", L"nissan", L"subaru", L"mazda", L"lexus", L"acura",
        L"infiniti", L"hyundai", L"kia", L"volkswagen", L"porsche", L"audi", L"bmw", L"mercedes", L"ferrari",
        L"lamborghini", L"mclaren", L"bugatti", L"maserati", L"volvo", L"polestar", L"rivian", L"lucid",
        L"tesla", L"spacex", L"starlink", L"boeing", L"airbus", L"lockheed", L"northrop", L"raytheon",
        L"costco", L"walmart", L"kroger", L"safeway", L"loblaws", L"sobeys", L"shoppers", L"ikea",
        L"sephora", L"lululemon", L"aritzia", L"uniqlo", L"zara", L"patagonia", L"arcteryx", L"nike",
        L"adidas", L"puma", L"reebok", L"underarmour", L"starbucks", L"chipotle", L"chickfila", L"mcdonalds",
        L"wendys", L"popeyes", L"dominos", L"panera", L"timhortons", L"rogers", L"telus", L"fido", L"koodo",
        L"verizon", L"tmobile", L"comcast", L"xfinity", L"fedex", L"ups", L"dhl", L"usps", L"purolator",
        L"deloitte", L"mckinsey", L"bain", L"bcg", L"accenture", L"kpmg", L"pwc", L"ey", L"pfizer",
        L"moderna", L"novartis", L"roche", L"merck", L"abbvie", L"amgen", L"gilead", L"biogen", L"illumina",
        L"medtronic",

        // Workplace, business, academic, & chat short forms
        L"wfh", L"ooo", L"pto", L"eod", L"eow", L"eom", L"eoy", L"eta", L"fyi", L"asap", L"tbd", L"tba",
        L"rsvp", L"bcc", L"fwd", L"attn", L"mgmt", L"dept", L"govt", L"intl", L"corp", L"llc", L"swe",
        L"sde", L"mle", L"kpi", L"okr", L"roi", L"arr", L"mrr", L"cac", L"ltv", L"saas", L"paas", L"iaas",
        L"gtm", L"mvp", L"prd", L"rfc", L"sla", L"nda", L"msa", L"sow", L"rfp", L"ytd", L"mtd", L"qtd",
        L"qoq", L"yoy", L"bps", L"etf", L"ipo", L"esg", L"reit", L"rrsp", L"tfsa", L"fhsa", L"ira", L"roth",
        L"cra", L"irs", L"pls", L"plz", L"thx", L"tysm", L"lmk", L"hmu", L"btw", L"imo", L"imho", L"afaik",
        L"iirc", L"tldr", L"fwiw", L"ymmv", L"irl", L"ngl", L"tbh", L"idk", L"idc", L"ikr", L"nvm", L"omw",
        L"brb", L"gtg", L"ttyl", L"wyd", L"wya", L"wbu", L"hbu", L"hyd", L"smh", L"fomo", L"yolo", L"pov",
        L"dms", L"pfp", L"nocap", L"lowkey", L"highkey", L"bruh", L"gng", L"dawg", L"homie", L"bestie",
        L"sus", L"ggs", L"glhf", L"afk", L"dps", L"npc", L"wdym", L"iykyk", L"tfw", L"mfw", L"ftw", L"afaict",
        L"lgtm", L"ptal", L"wip", L"nack", L"vs", L"approx", L"avg", L"qty", L"amt", L"outro", L"prof",
        L"tas", L"gpa", L"gmat", L"mcat", L"lsat", L"stem", L"ece", L"bmath", L"bsc", L"beng", L"msc", L"meng",
        L"mba", L"phd", L"postdoc", L"coop", L"midterm", L"midterms", L"pset", L"psets", L"lec", L"tut",
        L"orgo", L"biochem", L"neuro", L"polisci", L"uoft", L"ubc", L"sfu", L"mcgill", L"mcmaster",
        L"yorku", L"tmu", L"cmu", L"caltech", L"ucla", L"ucsd", L"nyu", L"upenn", L"uiuc", L"umich", L"utaustin",

        // Modern single-word technical/workplace compounds (prevents false splits & mangling)
        L"worktree", L"codebase", L"monorepo", L"microfrontend", L"autosave", L"autofill", L"autocorrect",
        L"hotfix", L"lockfile", L"logfile", L"runbook", L"playbook", L"standup", L"roadmap", L"timeline",
        L"checklist", L"wireframe", L"onboarding", L"offboarding", L"upsell", L"downvote", L"upvote",
        L"repost", L"unfollow", L"retweet", L"livestream", L"podcast", L"webinar", L"paywall", L"burnout",
        L"mindset", L"coworker", L"roommate", L"classmate", L"teammate", L"housemate", L"soulmate",
        L"biweekly", L"bimonthly", L"preprint", L"precompute", L"dataloader", L"tokenizer", L"quantized",
        L"finetune", L"embeddings", L"reranker", L"subagent", L"guardrail", L"telemetry", L"subtask",
        L"backfill", L"keyframe", L"rehydration", L"username", L"filename", L"hostname", L"pathname",
        L"classname", L"timestamp", L"timezone", L"stylesheet", L"spreadsheet", L"screenshot", L"screenshare",
        L"screencast", L"slideshow", L"workflow", L"workload", L"workspace", L"workstation", L"workday",
        L"workweek", L"datatype", L"dataset", L"dataframe", L"metadata", L"middleware", L"firmware",
        L"malware", L"ransomware", L"spyware", L"adware", L"benchmark", L"dropdown", L"popup", L"tooltip",
        L"sidebar", L"navbar", L"toolbar", L"menubar", L"statusbar", L"scrollbar", L"checkbox", L"textbox",
        L"searchbar", L"titlebar", L"trackpad", L"touchpad", L"touchscreen", L"keycode", L"keystroke",
        L"keycap", L"hotkey", L"clipboard", L"sandbox", L"flagship", L"startup", L"scaleup", L"spinout",
        L"rollout", L"buyout", L"dropout", L"hangout", L"payout", L"readout", L"timeout", L"breakout",
        L"checkout", L"fallback", L"rollback", L"callback", L"feedback", L"kickback", L"playback",
        L"drawback", L"setback", L"pushback", L"walkthrough", L"breakthrough", L"throughput", L"passthrough",
        L"overfit", L"underfit", L"overhaul", L"overwrite", L"overclock", L"underclock", L"offload",
        L"preload", L"reload", L"upload", L"download", L"sideload", L"payload",

        // Common global human names missing from the 1990s US-centric 82K frequency dictionary
        L"lakshman", L"lakshmanan", L"priya", L"arjun", L"rohan", L"ananya", L"aarav", L"karan", L"nikhil",
        L"shreya", L"kabir", L"vikram", L"aditya", L"ishaan", L"diya", L"riya", L"tanvi", L"vansh",
        L"siddharth", L"devika", L"meera", L"sneha", L"pooja", L"rahul", L"rohit", L"amit", L"ankit",
        L"prashant", L"varun", L"pranav", L"kavin", L"harsha", L"akhil", L"ayush", L"harsh", L"yash",
        L"dhruv", L"reyansh", L"vivaan", L"saanvi", L"aadhya", L"kavya", L"nisha", L"neha", L"swati",
        L"shruti", L"kriti", L"aisha", L"zoya", L"sanya", L"tanya", L"divya", L"surya", L"karthik",
        L"deepak", L"manish", L"rajesh", L"suresh", L"ramesh", L"ganesh", L"mahesh", L"naresh", L"dinesh",
        L"vineet", L"vivek", L"gautam", L"gaurav", L"saurabh", L"abhishek", L"ashish", L"mayank", L"mohit",
        L"sumit", L"puneet", L"sachin", L"tarun", L"kunal", L"vishal", L"kushal", L"rishi", L"nithin",
        L"nitin", L"shiva", L"krishna", L"lakshmi", L"ramanathan", L"subramanian", L"srinivas", L"venkat",
        L"yuki", L"haruki", L"sora", L"satoshi", L"kenji", L"akira", L"yumi", L"sakura", L"minjun",
        L"jiwon", L"hyun", L"seojun", L"jiyeon", L"yifan", L"haoran", L"xinyi", L"fatima", L"omar",
        L"zain", L"layla", L"tariq", L"tarek", L"amir", L"nadia", L"youssef", L"hassan", L"hussein",
        L"ibrahim", L"khalid", L"salma", L"amira", L"leila", L"farah", L"mateo", L"aiden", L"chloe",
        L"liam", L"noah", L"zoe", L"maya", L"lukas", L"soren", L"freya", L"astrid", L"chiara", L"matteo",
        L"alejandro", L"camila", L"valeria", L"thiago", L"beatriz", L"niamh", L"siobhan", L"callum",
        L"declan", L"ewan", L"dante", L"elias", L"gideon", L"idris", L"juno", L"kira", L"leif", L"mira",
        L"nico", L"orla", L"petra", L"quinn", L"tessa", L"uma", L"vera", L"wren", L"xander", L"yara",
        L"kaelen"
    };
    return kProtected.count(lowerTyped) > 0;
}

// Protects CamelCase/PascalCase programming identifiers (e.g. "getUserName", "useState", "handleClick",
// "SymSpellDict") without blocking accidental missed-space prose like "whenI" or "twoWords".
static bool isCamelCaseCodeIdentifier(const std::wstring& typed) {
    if (typed.size() < 4) return false;
    int humps = 0;
    size_t firstHump = 0;
    for (size_t i = 1; i < typed.size(); ++i) {
        if (chars::isLower(typed[i - 1]) && chars::isUpper(typed[i])) {
            ++humps;
            if (humps == 1) firstHump = i;
        }
    }
    // Single lowercase prefix followed by 2+ uppercase letters (e.g. "mRNA", "eGPU", "eSIM", "gRPC", "iOS", "vRAM").
    // Inverted CapsLock on real common words ("hELLO", "tHIS") was already repaired in Stage 2 above.
    if (chars::isLower(typed[0]) && typed.size() >= 3) {
        bool restAllUpper = true;
        for (size_t i = 1; i < typed.size(); ++i) {
            if (!chars::isUpper(typed[i])) { restAllUpper = false; break; }
        }
        if (restAllUpper) return true;
    }

    // 2+ internal CamelCase transitions (e.g. "getUserName", "MainTrayApp", "UndoStateMachine")
    if (humps >= 2) return true;
    if (humps != 1) return false;

    // Single-hump PascalCase like "MacBook", "YouTube", "SwiftUI", "MyClass" where first char is Upper
    // and the right half isn't standalone "I" (keeps "WhenI", "ThatI", "IfI" splitting intact!)
    if (chars::isUpper(typed[0])) {
        std::wstring rightPart = typed.substr(firstHump);
        if (rightPart != L"I") {
            return true;
        }
        return false;
    }

    // Single-hump camelCase starting lowercase with a common code verb/noun prefix (e.g. "useState", "getUser", "onClick")
    std::wstring prefix = typed.substr(0, firstHump);
    static const std::unordered_set<std::wstring> kCodePrefixes = {
        L"use", L"get", L"set", L"is", L"has", L"on", L"handle", L"fetch", L"load", L"save",
        L"parse", L"render", L"create", L"update", L"delete", L"init", L"sync", L"async",
        L"btn", L"nav", L"req", L"res", L"ctx", L"cfg", L"err", L"idx", L"str", L"num",
        L"val", L"key", L"max", L"min", L"add", L"remove", L"toggle", L"check", L"find",
        L"build", L"run", L"start", L"stop", L"open", L"close", L"show", L"hide", L"clear",
        L"reset", L"send", L"read", L"write", L"push", L"pop", L"sort", L"map", L"filter",
        L"reduce", L"format", L"validate", L"compute", L"resolve", L"apply", L"emit", L"dispatch"
    };
    return kCodePrefixes.count(prefix) > 0;
}

// Bound morphological prefixes that should never be split away from a stem (e.g. "cofactor" != "co factor").
static bool isBoundMorphologicalPrefix(const std::wstring& w) {
    static const std::unordered_set<std::wstring> kBoundPrefixes = {
        L"co", L"re", L"un", L"pre", L"sub", L"non", L"dis", L"mis", L"anti", L"auto",
        L"semi", L"mini", L"micro", L"macro", L"multi", L"meta", L"mono", L"poly", L"neo",
        L"omni", L"pseudo", L"ultra", L"hyper", L"inter", L"intra", L"trans", L"de", L"bi",
        L"tri", L"ex", L"bio", L"geo", L"eco", L"cyber", L"crypto", L"tele", L"thermo",
        L"hydro", L"aero", L"astro", L"neuro", L"psych", L"techno", L"retro", L"proto"
    };
    return kBoundPrefixes.count(w) > 0;
}

// Valid short segments in hyphenated compound words (e.g. "co-op", "e-mail", "t-shirt", "on-device", "24-hour")
static bool isValidHyphenSegment(const std::wstring& lowerSeg) {
    if (lowerSeg.empty()) return false;
    if (lowerSeg.size() == 1 && chars::isAlnum(lowerSeg[0])) return true;
    bool allDigits = true;
    for (wchar_t c : lowerSeg) {
        if (!chars::isDigit(c)) { allDigits = false; break; }
    }
    if (allDigits) return true;
    if (isBoundMorphologicalPrefix(lowerSeg)) return true;
    static const std::unordered_set<std::wstring> kShortHyphenParts = {
        L"op", L"in", L"on", L"up", L"out", L"off", L"by", L"to", L"of", L"at", L"as",
        L"no", L"so", L"bit", L"end", L"mid", L"all", L"non", L"pre", L"pro", L"self"
    };
    return kShortHyphenParts.count(lowerSeg) > 0;
}

// Collapses accidental key-bounce / repeated letters (3+ identical consecutive chars) like
// "realllly" -> "really", "hellooo" -> "hello", "pleeease" -> "please", "goood" -> "good".
// Requires resulting word length >= 4 and frequency >= 50,000 so short chat interjections stay untouched.
static std::wstring tryCollapseRepeatedChars(const std::wstring& lowerTyped, const SymSpellDict& dict) {
    bool hasTriple = false;
    for (size_t i = 2; i < lowerTyped.size(); ++i) {
        if (chars::isAlpha(lowerTyped[i]) &&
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

// Short or rare words are too easy to hit by accident: "paty" is "party", not "patty".
static constexpr size_t kLongEnough = 6;
static constexpr int64_t kCommonWord = 1000000;

static bool isDoubledLetterSlip(const std::wstring& typed, const Suggestion& s) {
    return typed.size() >= kLongEnough && s.count >= kCommonWord && differsOnlyInDoubledLetters(typed, s.term);
}

// A very common word with one letter left out.
static bool isDroppedLetterOf(const std::wstring& typed, const Suggestion& s) {
    return typed.size() >= kLongEnough && s.distance == 1 && typed.size() + 1 == s.term.size() && s.count >= 20000000;
}

static constexpr double kDoubledLetterBonus = 2.5;
static constexpr double kSameSoundBonus1 = 0.5;
static constexpr double kSameSoundBonus2 = 1.5;

static CorrectionResult correctWordImpl(const std::wstring& typed,
                                        const SymSpellDict& dict,
                                        const AppConfig& cfg,
                                        bool isSentenceStart,
                                        const std::wstring& prevWord,
                                        wchar_t delimiter,
                                        int depth) {
    CorrectionResult result;
    result.didCorrect = false;
    result.corrected = typed;

    if (typed.empty() || typed.size() > 32) return result;

    std::wstring lowerTyped = toLower(typed);

    // 0a. User-configured ignore words (case-insensitive)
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

    // 0b. Numeric, code, URL, flag, and symbol tokens
    if (isProtectedNumericOrCodeToken(typed, lowerTyped)) return result;

    // 0c. Domain/filename root immediately before '.', '/', or ':' (e.g. "gmail.com", "index.html", "www.google.com")
    if ((delimiter == L'.' || delimiter == L'/' || delimiter == L':') && isDomainRootOrFilename(lowerTyped)) {
        return result;
    }

    // Extract clean previous word for bigram & proper-noun context
    std::wstring cleanPrev;
    for (wchar_t c : prevWord) {
        if (chars::isAlnum(c) || c == L'\'') {
            cleanPrev.push_back(chars::toLower(c));
        }
    }

    // 0d. Built-in protected companies, banks, brands, tech tools, short forms, modern compounds, and global names
    if (isProtectedEntityOrShorthand(lowerTyped)) {
        return result;
    }

    // 0e. Possessive "'s" / "’s" handling (e.g. "monday's" -> "Monday's", "cofactor's" -> untouched, "tommorow's" -> "tomorrow's")
    if (depth == 0 && typed.size() >= 4) {
        wchar_t penult = typed[typed.size() - 2];
        wchar_t last = chars::toLower(typed.back());
        if ((penult == L'\'' || penult == L'\u2019') && last == L's' && kCommonExpansions.find(lowerTyped) == kCommonExpansions.end()) {
            std::wstring base = typed.substr(0, typed.size() - 2);
            std::wstring suffix = typed.substr(typed.size() - 2);
            auto baseRes = correctWordImpl(base, dict, cfg, isSentenceStart, prevWord, delimiter, depth + 1);
            if (baseRes.didCorrect) {
                result.didCorrect = true;
                result.corrected = baseRes.corrected + suffix;
                result.editDistance = baseRes.editDistance;
            }
            return result;
        }
    }

    // 0f. Hyphenated compound word support (e.g. "on-device", "co-op", "real-tiem" -> "real-time", "mid-december" -> "mid-December")
    if (depth == 0 && typed.find(L'-') != std::wstring::npos && typed.front() != L'-' && typed.back() != L'-') {
        std::vector<std::wstring> parts;
        size_t start = 0;
        while (start < typed.size()) {
            size_t dash = typed.find(L'-', start);
            if (dash == std::wstring::npos) {
                parts.push_back(typed.substr(start));
                break;
            }
            parts.push_back(typed.substr(start, dash - start));
            start = dash + 1;
        }
        if (parts.size() >= 2 && parts.size() <= 4) {
            bool anyChanged = false;
            std::wstring rebuilt;
            for (size_t idx = 0; idx < parts.size(); ++idx) {
                if (idx > 0) rebuilt.push_back(L'-');
                const std::wstring& seg = parts[idx];
                std::wstring lowerSeg = toLower(seg);
                if (seg.empty()) {
                    return result; // double hyphen "--" inside token: leave untouched
                }
                if (isValidHyphenSegment(lowerSeg)) {
                    if (idx == 0 && cfg.sentenceCorrectionEnabled && isSentenceStart && chars::isLower(seg[0])) {
                        std::wstring cap = seg;
                        cap[0] = chars::toUpper(cap[0]);
                        rebuilt += cap;
                        anyChanged = true;
                    } else {
                        rebuilt += seg;
                    }
                } else {
                    auto segRes = correctWordImpl(seg, dict, cfg, (idx == 0 && isSentenceStart), (idx == 0 ? prevWord : parts[idx - 1]), L'-', depth + 1);
                    if (segRes.didCorrect && segRes.corrected.find(L' ') == std::wstring::npos) {
                        rebuilt += segRes.corrected;
                        anyChanged = true;
                    } else {
                        rebuilt += seg;
                    }
                }
            }
            if (anyChanged && rebuilt != typed) {
                result.didCorrect = true;
                result.corrected = rebuilt;
                result.editDistance = 1;
            }
            return result;
        }
    }

    if (typed.size() > 24) return result;

    // 1. Check contractions and explicit auto-cleanups (with context-aware guards)
    auto expIt = kCommonExpansions.find(lowerTyped);
    if (expIt != kCommonExpansions.end()) {
        // Preserve ALL-CAPS acronyms that collide with short expansions ("OG", "OT", "ID", "IM", "ILL")
        if ((lowerTyped == L"og" || lowerTyped == L"ot" || lowerTyped == L"id" ||
             lowerTyped == L"im" || lowerTyped == L"ill") && isAllUpper(typed)) {
            return result;
        }
        // Preserve lowercase "i." in "i.e." (unless clearly pronoun context like "you and i.")
        if (lowerTyped == L"i" && delimiter == L'.' && !isSentenceStart &&
            cleanPrev != L"and" && cleanPrev != L"or" && cleanPrev != L"than" &&
            cleanPrev != L"as" && cleanPrev != L"but") {
            return result;
        }
        // Context-aware disambiguation for "user id", "feel ill", "it lets"
        if (lowerTyped == L"id" && isIdNounContext(cleanPrev)) {
            return result;
        }
        if (lowerTyped == L"ill" && isIllAdjectiveContext(cleanPrev)) {
            return result;
        }
        if (lowerTyped == L"lets" && isThirdPersonLetsContext(cleanPrev)) {
            return result;
        }

        std::wstring exp = expIt->second;
        if (isAllUpper(typed) && exp.find(L' ') == std::wstring::npos &&
            lowerTyped != L"i" && lowerTyped != L"im" && lowerTyped != L"ive" &&
            lowerTyped != L"id" && lowerTyped != L"ill" && lowerTyped != L"i'm" &&
            lowerTyped != L"i've" && lowerTyped != L"i'd" && lowerTyped != L"i'll") {
            for (auto& c : exp) c = chars::toUpper(c);
        } else if ((cfg.sentenceCorrectionEnabled && isSentenceStart) || isCapitalized(typed) || isStickyShift(typed)) {
            if (!exp.empty()) exp[0] = chars::toUpper(exp[0]);
        }
        if (exp != typed) {
            result.didCorrect = true;
            result.corrected = exp;
            result.editDistance = 1;
            return result;
        }
        return result;
    }

    // 2. Check if already valid dictionary word
    //    Also repairs inverted CapsLock ("hELLO" -> "Hello"), sticky-shift ("THis" -> "This", "THe" -> "The"),
    //    and auto-capitalizes unambiguous proper nouns (days, months, US states, Canadian provinces, countries, cities, languages).
    if (dict.hasWord(lowerTyped)) {
        if (isInvertedCapsLock(typed, lowerTyped, dict)) {
            result.didCorrect = true;
            result.corrected = lowerTyped;
            result.corrected[0] = chars::toUpper(result.corrected[0]);
            result.editDistance = 1;
            return result;
        }
        if (isStickyShift(typed) || isStickyShift3(typed, lowerTyped, dict)) {
            result.didCorrect = true;
            result.corrected = lowerTyped;
            result.corrected[0] = chars::toUpper(result.corrected[0]);
            result.editDistance = 1;
            return result;
        }
        if (cfg.sentenceCorrectionEnabled && !isAllUpper(typed) && chars::isLower(typed[0]) &&
            shouldAutoCapitalizeProperNoun(lowerTyped, cleanPrev)) {
            result.didCorrect = true;
            result.corrected = typed;
            result.corrected[0] = chars::toUpper(result.corrected[0]);
            result.editDistance = 0;
            return result;
        }
        if (cfg.sentenceCorrectionEnabled && isSentenceStart && chars::isLower(typed[0])) {
            result.didCorrect = true;
            result.corrected = typed;
            result.corrected[0] = chars::toUpper(result.corrected[0]);
            result.editDistance = 0;
            return result;
        }
        result.didCorrect = false;
        result.corrected = typed;
        return result;
    }

    if (typed.size() <= 2) {
        if (cfg.sentenceCorrectionEnabled && isSentenceStart && chars::isLower(typed[0])) {
            result.didCorrect = true;
            result.corrected = typed;
            result.corrected[0] = chars::toUpper(result.corrected[0]);
            result.editDistance = 0;
            return result;
        }
        return result;
    }

    // 2a. Universal ALL-CAPS acronym protection (len 2..6):
    //     Unambiguous typos like "TEH" / "RECIEVE" were already handled in Step 1 above.
    //     Unknown short ALL-CAPS words like "IBM", "BMO", "RBC", "CIBC", "NVDA", "YYZ", "NATO" stay untouched!
    if (isAllUpper(typed) && typed.size() <= 6) {
        return result;
    }

    // 2b. Key-bounce / repeated-letter collapsing (e.g. "hellooo" -> "hello", "realllly" -> "really")
    std::wstring collapsed = tryCollapseRepeatedChars(lowerTyped, dict);
    if (!collapsed.empty()) {
        result.didCorrect = true;
        result.corrected = applyCasing(collapsed, typed);
        if (cfg.sentenceCorrectionEnabled && !result.corrected.empty() &&
            (isSentenceStart || (!isAllUpper(typed) && shouldAutoCapitalizeProperNoun(collapsed, cleanPrev)))) {
            result.corrected[0] = chars::toUpper(result.corrected[0]);
        }
        result.editDistance = 1;
        return result;
    }

    // 2c. CamelCase / PascalCase brand & code identifier protection (e.g. "MacBook", "YouTube", "useState", "getUserName")
    if (isCamelCaseCodeIdentifier(typed)) {
        return result;
    }

    bool isAllAlpha = true;
    for (wchar_t c : lowerTyped) {
        if (!chars::isAlpha(c)) {
            isAllAlpha = false;
            break;
        }
    }

    // 2d. Mid-sentence Title Case proper-noun restraint:
    //     If the user deliberately capitalized the first letter mid-sentence (e.g. a person's name or company
    //     like "Kaelen", "Srinivas", "Cofactor", "Priya"), never allow distance-2 guesses and require an
    //     extremely high-confidence transposition or ultra-common word for distance-1.
    const bool isMidSentenceTitleCase = !isSentenceStart && isSingleTitleCase(typed);

    int effectiveMaxDist = (typed.size() <= 4 || isMidSentenceTitleCase)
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
            if (isStickyShift(typed) || isStickyShift3(typed, lowerTyped, dict)) {
                result.didCorrect = true;
                result.corrected = lowerTyped;
                result.corrected[0] = chars::toUpper(result.corrected[0]);
                result.editDistance = 1;
                return result;
            }
            if (cfg.sentenceCorrectionEnabled && !isAllUpper(typed) && chars::isLower(typed[0]) &&
                (isSentenceStart || shouldAutoCapitalizeProperNoun(lowerTyped, cleanPrev))) {
                result.didCorrect = true;
                result.corrected = typed;
                result.corrected[0] = chars::toUpper(result.corrected[0]);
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

        // Strict restraint for mid-sentence intentional Title Case names/proper nouns
        if (isMidSentenceTitleCase) {
            bool isTransp = isAdjacentTransposition(lowerTyped, s.term);
            bool isProperDayMonthState = shouldAutoCapitalizeProperNoun(s.term, cleanPrev);
            if (!((isTransp && logCount >= 6.5) || (isProperDayMonthState && logCount >= 6.0) || logCount >= 8.2)) {
                continue;
            }
        }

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
        if (isDoubledLetterSlip(lowerTyped, s)) score += kDoubledLetterBonus;
        else if (s.count >= kCommonWord && soundsLikeSameWord(lowerTyped, s.term)) score += s.distance == 1 ? kSameSoundBonus1 : kSameSoundBonus2;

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
        if (chars::isLower(typed[i - 1]) && chars::isUpper(typed[i])) {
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

            // Never split bound morphological prefixes off real words (e.g. "cofactor", "subtask", "precompute")
            if (!isCamelAtSplit && isBoundMorphologicalPrefix(w1)) {
                continue;
            }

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

                // For mid-sentence Title-Case tokens, require a very strong real-English phrase bigram
                // (allows "Twowords" -> "Two words", "Ofcourse" -> "Of course", blocks proper names)
                if (isMidSentenceTitleCase && !isCamelAtSplit && biFreq < 500000) continue;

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
            else if (!best && !isMidSentenceTitleCase && cfg.maxDictionaryEditDistance >= 2 && w1.size() >= 3 && w2.size() >= 3 && dict.hasWord(w1)) {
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
            preferSplit = (bestSplitDist == 1 && bestSplitScore >= 12.0) &&
                          !(bestSplitBiFreq == 0 && soundsLikeSameWord(lowerTyped, best->term));
        } else if (best->distance == 1) {
            if (bestSplitIsCamel) {
                preferSplit = true;
            } else if (isDoubledLetterSlip(lowerTyped, *best)) {
                preferSplit = false; // "allready" is "already", not "all ready"
            } else if (isDroppedLetterOf(lowerTyped, *best)) {
                preferSplit = false; // "belive" is "believe", not "be live"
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
        std::wstring lowerC1 = toLower(c1);
        std::wstring lowerC2 = toLower(c2);

        if (c1 == L"i") {
            c1 = L"I";
        } else if (isAllUpper(typed)) {
            for (auto& c : c1) c = chars::toUpper(c);
        } else if ((cfg.sentenceCorrectionEnabled && (isSentenceStart || shouldAutoCapitalizeProperNoun(lowerC1, cleanPrev))) ||
                   isCapitalized(typed) || isStickyShift(typed)) {
            if (!c1.empty()) c1[0] = chars::toUpper(c1[0]);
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
            for (auto& c : c2) c = chars::toUpper(c);
        } else if (cfg.sentenceCorrectionEnabled && shouldAutoCapitalizeProperNoun(lowerC2, lowerC1)) {
            if (!c2.empty()) c2[0] = chars::toUpper(c2[0]);
        }

        result.corrected = c1 + L" " + c2;
        return result;
    }

    if (best) {
        result.didCorrect = true;
        result.corrected = applyCasing(best->term, typed);
        if (cfg.sentenceCorrectionEnabled && !result.corrected.empty() &&
            (isSentenceStart || (!isAllUpper(typed) && shouldAutoCapitalizeProperNoun(best->term, cleanPrev)))) {
            result.corrected[0] = chars::toUpper(result.corrected[0]);
        }
        result.editDistance = best->distance;
        return result;
    }

    if (cfg.sentenceCorrectionEnabled && isSentenceStart && chars::isLower(typed[0])) {
        result.didCorrect = true;
        result.corrected = typed;
        result.corrected[0] = chars::toUpper(result.corrected[0]);
        result.editDistance = 0;
        return result;
    }

    return result;
}

CorrectionResult correctWord(const std::wstring& typed,
                             const SymSpellDict& dict,
                             const AppConfig& cfg,
                             bool isSentenceStart,
                             const std::wstring& prevWord,
                             wchar_t delimiter) {
    CorrectionResult r = correctWordImpl(typed, dict, cfg, isSentenceStart, prevWord, delimiter, 0);
    // Leave the word as typed rather than reach for the next best match: whoever meant it does not want "ducking".
    if (r.didCorrect && toLower(r.corrected) != toLower(typed) && containsCrudeWord(r.corrected)) {
        r = CorrectionResult{};
        r.corrected = typed;
    }
    return r;
}
