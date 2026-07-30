#pragma once

#include "rook/session.hpp"

#include <filesystem>
#include <string>

namespace rook {

class ScopeSnapshotWriter final {
  public:
    [[nodiscard]] std::string serialise(const ViewModel& view) const;
    void write(const ViewModel& view,
               const std::filesystem::path& path) const;
};

}  // namespace rook
