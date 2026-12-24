// Gives every different name one small number, so comparing names is comparing integers.
#pragma once

#include "core/arena.hpp"

#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gijk {

// A uint32_t that cannot be mixed up with other indexes. The empty name is always 0.
enum class SymId : std::uint32_t { Empty = 0 };

class Interner {
public:
    Interner() { intern(""); }

    SymId intern(std::string_view name) {
        if (auto it = ids_.find(name); it != ids_.end()) return it->second;
        if (names_.size() > std::numeric_limits<std::uint32_t>::max()) std::abort();
        const auto id = static_cast<SymId>(names_.size());
        const std::string_view stored = arena_.copy(name);
        names_.push_back(stored);
        ids_.emplace(stored, id);
        return id;
    }

    // The text stays valid as long as the interner.
    std::string_view text(SymId id) const {
        assert(static_cast<std::size_t>(id) < names_.size());
        return names_[static_cast<std::size_t>(id)];
    }

    std::size_t size() const { return names_.size(); }

private:
    Arena arena_;
    std::vector<std::string_view> names_;
    std::unordered_map<std::string_view, SymId> ids_;
};

} // namespace gijk
