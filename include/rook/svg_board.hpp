#pragma once

#include "rook/session.hpp"

#include <filesystem>
#include <iosfwd>
#include <string>

namespace rook {

class SvgBoardRenderer final {
  public:
    void draw(const ViewModel& view, std::ostream& output) const;
    [[nodiscard]] std::string render(const ViewModel& view) const;
    void write(const ViewModel& view,
               const std::filesystem::path& path) const;
};

}  // namespace rook
