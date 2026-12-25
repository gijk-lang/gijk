// Where values live, as the checker sees it. This is the type `Sym` of proofs/Model.lean.
#pragma once

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace gijk::verify {

struct Sym {
    enum class Kind : std::uint8_t {
        Heap, // lives as long as it is needed
        Dest, // the region shared by all `inout` parameters
        Arg,  // the region of a parameter that is passed by value
        Reg,  // the region passed as an `inout Region` parameter
        Loc,  // a `region` block of this function; index: how many are around it
    } kind = Kind::Heap;
    std::uint32_t index = 0; // Arg and Reg: which parameter

    friend auto operator<=>(const Sym&, const Sym&) = default;
};

// def outlives : Sym → Sym → Bool
//   | .heap, _ => true
//   | .loc j, .loc k => decide (j ≤ k)
//   | .loc _, _ => false
//   | _, .loc _ => true
//   | .arg _, .dest => true
//   | a, b => decide (a = b)
constexpr bool outlives(Sym a, Sym b) {
    using K = Sym::Kind;
    if (a.kind == K::Heap) return true;
    if (a.kind == K::Loc) return b.kind == K::Loc && a.index <= b.index;
    if (b.kind == K::Loc) return true;
    if (a.kind == K::Arg && b.kind == K::Dest) return true;
    return a == b;
}

// The regions of a value: `List Sym` in the model. A struct can be made from values of several regions, and then it is
// usable while all of them are there. Only those that no other one covers are kept.
class Regions {
public:
    Regions() : all_{Sym{}} {}
    Regions(Sym s) : all_{s} {} // NOLINT: one region is a region

    const std::vector<Sym>& all() const { return all_; }
    // def addSym (l : List Sym) (s : Sym) : List Sym :=
    //   if l.any fun h => outlives s h then l else insertSym s (l.filter fun h => !outlives h s)
    // def join (as bs : List Sym) : List Sym := bs.foldl addSym as
    void add(const Regions& other) {
        for (const Sym s : other.all_) {
            if (std::any_of(all_.begin(), all_.end(), [&](Sym have) { return outlives(s, have); })) continue;
            std::erase_if(all_, [&](Sym have) { return outlives(have, s); });
            all_.push_back(s);
        }
        std::sort(all_.begin(), all_.end());
    }
    // def outlivesAll (as bs : List Sym) : Bool := as.all fun a => bs.any fun b => outlives a b
    bool outlives_all(const Regions& other) const { return !first_too_short(other); }
    // The first part that can end before `other`; null when there is none.
    const Sym* first_too_short(const Regions& other) const {
        for (const Sym& a : all_)
            if (std::none_of(other.all_.begin(), other.all_.end(), [&](Sym b) { return outlives(a, b); })) return &a;
        return nullptr;
    }

    friend bool operator==(const Regions&, const Regions&) = default;

private:
    std::vector<Sym> all_; // sorted, never empty
};

} // namespace gijk::verify
