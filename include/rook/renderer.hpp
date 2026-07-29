#pragma once

#include "rook/session.hpp"

#include <iosfwd>
#include <string>
#include <string_view>

namespace rook {

class TerminalRenderer final {
  public:
    explicit TerminalRenderer(bool ansi);

    void banner(std::ostream& output) const;
    void draw(const ViewModel& view, std::ostream& output) const;
    void clear(std::ostream& output) const;

  private:
    bool ansi_ = false;

    [[nodiscard]] std::string colour(std::string_view code) const;
};

}  // namespace rook
