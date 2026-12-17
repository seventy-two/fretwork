#include "playorder.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>

namespace fw {
namespace {

struct RepeatGroup {
    std::vector<int> bars;
    int opening = -1;
    std::vector<int> closings;
    bool closed = false;
};

// groupsOf puts every bar in a repeat group as alphaTab's Score does.
std::vector<int> groupsOf(const Score& s, std::vector<RepeatGroup>& groups) {
    std::vector<int> groupOf(s.masterBars.size(), -1);
    std::vector<int> open;  // indexes into groups
    int current = -1, properlyOpened = 0;
    for (const auto& mb : s.masterBars) {
        if (mb.repeatStart) {
            if (current >= 0 && groups[size_t(current)].closed) {
                open.pop_back();
                properlyOpened--;
            }
            groups.emplace_back();
            current = int(groups.size()) - 1;
            open.push_back(current);
            properlyOpened++;
        } else if (current < 0) {
            groups.emplace_back();
            current = int(groups.size()) - 1;
            open.push_back(current);
        }
        auto& g = groups[size_t(current)];
        if (g.opening < 0) g.opening = mb.index;
        g.bars.push_back(mb.index);
        groupOf[size_t(mb.index)] = current;
        if (mb.repeatCount > 0) {
            g.closings.push_back(mb.index);
            g.closed = true;
            if (properlyOpened > 1) {
                open.pop_back();
                properlyOpened--;
                current = open.empty() ? -1 : open.back();
            }
        }
    }
    return groupOf;
}

class Repeat {
public:
    Repeat(const Score& s, const RepeatGroup* g, bool finalPass) : s_(s), group(g) {
        for (int b : g->bars) hasEndings_ |= s.masterBars[size_t(b)].alternateEndings != 0;
        for (int c : g->closings) iterations_.push_back(finalPass ? std::max(0, s.masterBars[size_t(c)].repeatCount - 1) : 0);
        if (finalPass)
            for (int i : iterations_) pass_ = std::max(pass_, i);
    }

    bool IsPlayed(const MasterBar& mb) {
        int endings = mb.alternateEndings;
        if (endings == 0) endings = currentEndings_;
        else currentEndings_ = endings;
        return endings == 0 || (pass_ < 31 && (endings & (1 << pass_)) != 0);
    }

    // OnClosing: 0 carry on, 1 go back to the opening, 2 the repeat's done.
    int OnClosing(const MasterBar& closing, bool played) {
        const auto& closings = group->closings;
        bool last = closing.index == closings.back();
        if (hasEndings_) {
            if (!played && !last) return 0;
            if (pass_ < closing.repeatCount - 1) {
                pass_++;
                currentEndings_ = 0;
                return 1;
            }
            return last ? 2 : 0;
        }
        auto it = std::find(closings.begin(), closings.end(), closing.index);
        if (it == closings.end()) return 0;
        size_t ci = size_t(it - closings.begin());
        if (iterations_[ci] < closing.repeatCount - 1) {
            iterations_[ci]++;
            for (size_t i = 0; i < ci; i++) iterations_[i] = 0;
            currentEndings_ = 0;
            return 1;
        }
        return last ? 2 : 0;
    }

    bool WillRepeat(const MasterBar& mb) const {
        const auto& closings = group->closings;
        for (size_t i = 0; i < closings.size(); i++) {
            if (closings[i] >= mb.index) {
                int done = hasEndings_ ? pass_ : iterations_[i];
                if (done < s_.masterBars[size_t(closings[i])].repeatCount - 1) return true;
            }
        }
        return false;
    }

    const Score& s_;
    const RepeatGroup* group;

private:
    bool hasEndings_ = false;
    int pass_ = 0;
    std::vector<int> iterations_;
    int currentEndings_ = 0;
};

struct Jump {
    Direction jump;
    std::optional<Direction> target, playUntil, continueAt;
};

const Jump kJumps[] = {
    {Direction::DaCapo, {}, {}, {}},
    {Direction::DaCapoAlCoda, {}, Direction::DaCoda, Direction::Coda},
    {Direction::DaCapoAlDoubleCoda, {}, Direction::DaDoubleCoda, Direction::DoubleCoda},
    {Direction::DaCapoAlFine, {}, Direction::Fine, {}},
    {Direction::DalSegno, Direction::Segno, {}, {}},
    {Direction::DalSegnoAlCoda, Direction::Segno, Direction::DaCoda, Direction::Coda},
    {Direction::DalSegnoAlDoubleCoda, Direction::Segno, Direction::DaDoubleCoda, Direction::DoubleCoda},
    {Direction::DalSegnoAlFine, Direction::Segno, Direction::Fine, {}},
    {Direction::DalSegnoSegno, Direction::SegnoSegno, {}, {}},
    {Direction::DalSegnoSegnoAlCoda, Direction::SegnoSegno, Direction::DaCoda, Direction::Coda},
    {Direction::DalSegnoSegnoAlDoubleCoda, Direction::SegnoSegno, Direction::DaDoubleCoda, Direction::DoubleCoda},
    {Direction::DalSegnoSegnoAlFine, Direction::SegnoSegno, Direction::Fine, {}},
};

class Controller {
public:
    explicit Controller(const Score& s) : s_(s) { groupOf_ = groupsOf(s, groups_); }

    bool Finished() const { return index >= int(s_.masterBars.size()); }

    void ProcessCurrent() {
        const auto& mb = s_.masterBars[size_t(index)];
        enterRepeat(mb);
        shouldPlay = stack_.empty() || stack_.back().IsPlayed(mb);
    }

    void MoveNext() {
        if (moveWithDirections()) return;
        const auto& mb = s_.masterBars[size_t(index)];
        if (!stack_.empty() && mb.repeatCount > 1) {
            switch (stack_.back().OnClosing(mb, shouldPlay)) {
            case 1: index = stack_.back().group->opening; return;
            case 2: stack_.pop_back(); break;
            }
        }
        index++;
    }

    int index = 0;
    bool shouldPlay = true;

private:
    void enterRepeat(const MasterBar& mb) {
        int gi = groupOf_[size_t(mb.index)];
        if (gi < 0) return;
        const RepeatGroup* g = &groups_[size_t(gi)];
        if (!g->closed) return;
        for (auto& r : stack_)
            if (r.group == g) return;
        bool within = mb.index <= g->closings.back();
        if (mb.index == g->opening || (active_ && within)) stack_.emplace_back(s_, g, active_ != nullptr);
    }

    bool moveWithDirections() {
        const auto& mb = s_.masterBars[size_t(index)];
        if (!shouldPlay || mb.directions.empty()) return false;
        if (!active_) return takeJump(mb);
        if (active_->playUntil && mb.Has(*active_->playUntil)) return continueAfterJump(active_->continueAt);
        return false;
    }

    bool takeJump(const MasterBar& mb) {
        if (taken_.count(mb.index)) return false;
        for (auto& r : stack_)
            if (r.WillRepeat(mb)) return false;
        for (const auto& j : kJumps) {
            if (!mb.Has(j.jump)) continue;
            int target = j.target ? findTarget(*j.target, true) : 0;
            if (target < 0) continue;
            taken_.insert(mb.index);
            active_ = &j;
            stack_.clear();
            index = target;
            return true;
        }
        return false;
    }

    bool continueAfterJump(std::optional<Direction> at) {
        if (!at) {
            index = int(s_.masterBars.size());
            return true;
        }
        int coda = findTarget(*at, false);
        if (coda < 0) return false;
        active_ = nullptr;
        stack_.clear();
        index = coda;
        return true;
    }

    int findTarget(Direction d, bool backwardsFirst) const {
        int step = backwardsFirst ? -1 : 1;
        int i = find(d, step);
        return i >= 0 ? i : find(d, -step);
    }

    int find(Direction d, int step) const {
        for (int i = index; i >= 0 && i < int(s_.masterBars.size()); i += step)
            if (s_.masterBars[size_t(i)].Has(d)) return i;
        return -1;
    }

    const Score& s_;
    std::vector<RepeatGroup> groups_;
    std::vector<int> groupOf_;
    std::vector<Repeat> stack_;
    const Jump* active_ = nullptr;
    std::set<int> taken_;
};

}  // namespace

std::vector<BarPlay> PlayOrder(const Score& score) {
    std::vector<BarPlay> out;
    Controller c(score);
    std::map<int, int> seen;
    int tick = 0;
    // A guard against files whose repeats never end.
    size_t limit = score.masterBars.size() * 64 + 1024;
    while (!c.Finished() && out.size() < limit) {
        int i = c.index;
        c.ProcessCurrent();
        if (c.shouldPlay) {
            out.push_back({i, seen[i]++, tick});
            tick += score.masterBars[size_t(i)].Duration();
        }
        c.MoveNext();
    }
    return out;
}

}  // namespace fw
