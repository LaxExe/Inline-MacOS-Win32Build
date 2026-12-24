#include "core/text/crude_words.h"
#include "core/text/chars.h"
#include <unordered_set>

bool isCrudeWord(const std::wstring& w) {
    static const std::unordered_set<std::wstring> kWords = {
        L"fuck", L"fucks", L"fucking", L"fucked", L"fucker", L"fuckers", L"motherfucker", L"shit", L"shits", L"shitty", L"bullshit",
        L"bitch", L"bitches", L"bastard", L"ass", L"asses", L"asshole", L"assholes", L"dick", L"dicks", L"cock", L"cocks", L"cocksucker",
        L"pussy", L"pussies", L"cunt", L"cunts", L"slut", L"sluts", L"slutty", L"whore", L"whores", L"hooker", L"hookers",
        L"retard", L"retarded", L"nigger", L"niggers", L"nigga", L"niggas", L"faggot", L"faggots", L"fag", L"fags", L"dyke", L"tranny",
        L"shemale", L"shemales", L"kike", L"spic", L"chink", L"wetback", L"coon",
        L"porn", L"porno", L"pornography", L"pornographic", L"pornstar", L"sex", L"sexy", L"sexo", L"sexual", L"sexually", L"xxx", L"nude",
        L"nudes", L"nudity", L"naked", L"erotic", L"erotica", L"hentai", L"milf", L"milfs", L"gangbang", L"gangbangs", L"threesome", L"orgy",
        L"orgies", L"blowjob", L"blowjobs", L"handjob", L"handjobs", L"footjob", L"bukkake", L"bondage", L"bdsm", L"fetish", L"incest",
        L"cum", L"cums", L"cumming", L"cumshot", L"cumshots", L"jizz", L"creampie", L"deepthroat", L"facials", L"squirting", L"upskirt",
        L"upskirts", L"voyeur", L"horny", L"anal", L"anus", L"penis", L"vagina", L"clit", L"dildo", L"dildos", L"vibrator", L"vibrators",
        L"tits", L"titties", L"boob", L"boobs", L"busty", L"orgasm", L"orgasms", L"masturbate", L"masturbating", L"masturbation",
        L"ejaculation", L"rape", L"raped", L"raping", L"rapist", L"bestiality", L"zoophilia", L"pedo", L"escort", L"escorts", L"stripper",
        L"strippers", L"camgirl", L"playboy", L"swingers", L"twink", L"twinks", L"lesbians"};
    return kWords.count(w) > 0;
}

bool containsCrudeWord(const std::wstring& phrase) {
    std::wstring word;
    for (size_t i = 0; i <= phrase.size(); ++i) {
        if (i < phrase.size() && chars::isAlpha(phrase[i])) {
            word.push_back(chars::toLower(phrase[i]));
        } else if (!word.empty()) {
            if (isCrudeWord(word)) return true;
            word.clear();
        }
    }
    return false;
}
