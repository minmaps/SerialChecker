// Marks the fields of a fresh report that differ from a previously exported one.
#include "hw/Collector.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace hw {
namespace {

// A read that failed only because of missing rights is not a hardware change.
bool IsAccessNote(const std::string& v) { return v == "Requires administrator"; }

const Field* FindField(const Card& card, const std::string& label)
{
    const auto it = std::find_if(card.fields.begin(), card.fields.end(), [&](const Field& f) { return f.label == label; });
    return it == card.fields.end() ? nullptr : &*it;
}

bool SameValue(const Field& a, const Field& b)
{
    if (a.label == "Interface GUID") return _stricmp(a.value.c_str(), b.value.c_str()) == 0;
    return a.value == b.value;
}

bool SameInterface(const Card& a, const Card& b)
{
    const Field* fa = FindField(a, "Interface GUID");
    const Field* fb = FindField(b, "Interface GUID");
    return fa && fb && !fa->placeholder && !fb->placeholder && SameValue(*fa, *fb);
}

// Number of fields holding the same real value in both cards; placeholders say nothing about identity.
int Similarity(const Card& a, const Card& b)
{
    int n = 0;
    for (const auto& fa : a.fields) {
        if (fa.placeholder) continue;
        const Field* fb = FindField(b, fa.label);
        if (fb && !fb->placeholder && SameValue(fa, *fb)) ++n;
    }
    return n;
}

// Pairs each card of a section with its baseline card. Titles are not reliable identities (PhysicalDriveN shifts
// when a drive is added or re-enumerated), so cards sharing the most values are paired first, preferring the same
// title on ties. Cards that share nothing fall back to the same title, in order of occurrence.
std::vector<const Card*> MatchCards(const Section& current, const Section* baseline)
{
    std::vector<const Card*> match(current.cards.size(), nullptr);
    if (!baseline) return match;
    const auto& olds = baseline->cards;

    struct Pair {
        int score;
        bool sameInterface;
        bool sameTitle;
        size_t cur, old;
    };
    std::vector<Pair> pairs;
    for (size_t c = 0; c < current.cards.size(); ++c)
        for (size_t o = 0; o < olds.size(); ++o)
            if (int score = Similarity(current.cards[c], olds[o]); score > 0)
                pairs.push_back({ score, current.name == "Network" && SameInterface(current.cards[c], olds[o]),
                                  current.cards[c].title == olds[o].title, c, o });
    std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {
        if (a.sameInterface != b.sameInterface) return a.sameInterface;
        return a.score != b.score ? a.score > b.score : a.sameTitle > b.sameTitle;
    });

    std::vector<bool> used(olds.size());
    for (const auto& p : pairs)
        if (!match[p.cur] && !used[p.old]) {
            match[p.cur] = &olds[p.old];
            used[p.old] = true;
        }
    for (size_t c = 0; c < current.cards.size(); ++c)
        for (size_t o = 0; !match[c] && o < olds.size(); ++o)
            if (!used[o] && olds[o].title == current.cards[c].title) {
                match[c] = &olds[o];
                used[o] = true;
            }
    return match;
}

} // namespace

int ApplyDiff(Report& current, const Report& baseline)
{
    std::map<std::string, const Section*> before;
    for (const auto& s : baseline.sections) before[s.name] = &s;

    int total = 0;
    for (auto& s : current.sections) {
        s.changes = 0;
        auto it = before.find(s.name);
        std::vector<const Card*> match = MatchCards(s, it == before.end() ? nullptr : it->second);
        for (size_t i = 0; i < s.cards.size(); ++i) {
            Card& c = s.cards[i];
            c.changes = 0;
            const Card* old = match[i];
            for (auto& f : c.fields) {
                f.diff = Diff::None;
                f.previous.clear();
                const Field* prev = old ? FindField(*old, f.label) : nullptr;
                f.comparable = prev && !prev->placeholder && !f.placeholder &&
                               !IsAccessNote(prev->value) && !IsAccessNote(f.value);

                if (!prev) {
                    f.diff = Diff::Added;
                } else if (!SameValue(*prev, f) && !IsAccessNote(prev->value) && !IsAccessNote(f.value)) {
                    f.diff = Diff::Changed;
                    f.previous = prev->value;
                }
                if (f.diff != Diff::None) ++c.changes;
            }
            s.changes += c.changes;
        }
        total += s.changes;
    }
    return total;
}

void ClearDiff(Report& report)
{
    for (auto& s : report.sections) {
        s.changes = 0;
        for (auto& c : s.cards) {
            c.changes = 0;
            for (auto& f : c.fields) {
                f.diff = Diff::None;
                f.previous.clear();
                f.comparable = false;
            }
        }
    }
}

} // namespace hw
