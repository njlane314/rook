#include "rook/svg_board.hpp"

#include <atomic>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

#include <unistd.h>

namespace {

class TestSuite final {
  public:
    void check(const bool condition, const std::string_view description) {
        ++checks_;
        if (condition) {
            return;
        }
        ++failures_;
        std::cerr << "not ok " << checks_ << " - " << description << '\n';
    }

    template <typename Function>
    void expect_error(Function&& function,
                      const std::string_view description) {
        try {
            std::forward<Function>(function)();
            check(false, description);
        } catch (const std::exception&) {
            check(true, description);
        } catch (...) {
            check(false, description);
        }
    }

    [[nodiscard]] int finish() const {
        if (failures_ != 0) {
            std::cerr << "svg board: " << failures_ << " of " << checks_
                      << " checks failed\n";
            return EXIT_FAILURE;
        }
        std::cout << "svg board: " << checks_ << " checks passed\n";
        return EXIT_SUCCESS;
    }

  private:
    int checks_ = 0;
    int failures_ = 0;
};

class TemporaryDirectory final {
  public:
    TemporaryDirectory() {
        static std::atomic<unsigned long long> serial{0};
        path_ = std::filesystem::temp_directory_path() /
                ("rook-svg-board-test." +
                 std::to_string(static_cast<long long>(::getpid())) + "." +
                 std::to_string(serial.fetch_add(1)));
        std::filesystem::create_directory(path_);
    }

    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

  private:
    std::filesystem::path path_;
};

[[nodiscard]] std::size_t count(const std::string_view text,
                                const std::string_view needle) {
    std::size_t result = 0;
    std::size_t offset = 0;
    while ((offset = text.find(needle, offset)) != std::string_view::npos) {
        ++result;
        offset += needle.size();
    }
    return result;
}

[[nodiscard]] std::string read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

void write_fixture(const std::filesystem::path& path,
                   const std::string_view content) {
    std::ofstream output(path, std::ios::binary);
    output << content;
    if (!output) {
        throw std::runtime_error("cannot write SVG test fixture");
    }
}

rook::ViewModel example_view() {
    rook::ViewModel view;
    view.has_lesson = true;
    view.position = rook::Position::initial()
                        .play_uci("e2e4")
                        .play_uci("e7e5");
    view.title = "The centre <&> \"test\"'s";
    view.phase = "observe & compare";
    view.checkpoint_index = 1;
    view.checkpoint_count = 4;
    view.last_move = "e7e5";
    view.candidate_move = "g1f3";
    return view;
}

void test_document_and_board(TestSuite& suite) {
    const rook::SvgBoardRenderer renderer;
    const rook::ViewModel view = example_view();
    const std::string svg = renderer.render(view);

    suite.check(svg.starts_with(
                    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg "),
                "rendering is a standalone XML document");
    suite.check(svg.ends_with("</svg>\n"), "the SVG root is closed");
    suite.check(svg.find("xmlns=\"http://www.w3.org/2000/svg\"") !=
                    std::string::npos,
                "the SVG namespace is explicit");
    suite.check(svg.find("role=\"img\"") != std::string::npos &&
                    svg.find("aria-labelledby=\"rook-svg-title "
                             "rook-svg-description\"") != std::string::npos &&
                    svg.find("<title id=\"rook-svg-title\">") !=
                        std::string::npos &&
                    svg.find("<desc id=\"rook-svg-description\">") !=
                        std::string::npos,
                "the standalone image has an accessible name and description");
    suite.check(count(svg, "<rect class=\"square ") == 64,
                "the board contains exactly 64 squares");
    suite.check(count(svg, "data-role=\"piece\"") == 33,
                "the position pieces and candidate ghost are all present");
    suite.check(svg.find("class=\"square light\" data-square=\"a8\" "
                         "x=\"40\" y=\"96\"") != std::string::npos &&
                    svg.find("class=\"square dark\" data-square=\"a1\" "
                             "x=\"40\" y=\"656\"") != std::string::npos,
                "the board has fixed White-side orientation and square colours");
    suite.check(svg.find("data-square=\"a8\" data-piece=\"r\"") !=
                        std::string::npos &&
                    svg.find("data-square=\"e1\" data-piece=\"K\"") !=
                        std::string::npos,
                "ASCII piece marks retain side and square identity");
    suite.check(count(svg, "data-overlay=\"last-move\"") == 2 &&
                    svg.find("data-overlay=\"last-move\" "
                             "data-square=\"e7\"") != std::string::npos &&
                    svg.find("data-overlay=\"last-move\" "
                             "data-square=\"e5\"") != std::string::npos,
                "the last move highlights origin and destination");
    suite.check(count(svg, "data-overlay=\"candidate\"") == 1 &&
                    svg.find("data-overlay=\"candidate\" "
                             "data-square=\"f3\"") != std::string::npos &&
                    svg.find("class=\"piece candidate-ghost\" "
                             "data-role=\"piece\" data-square=\"f3\" "
                             "data-piece=\"N\"") != std::string::npos,
                "the candidate has a dashed destination and ghost piece");
    suite.check(svg.find("LAST MOVE  e7e5") != std::string::npos &&
                    svg.find("CANDIDATE  g1f3  //  UNGRADED") !=
                        std::string::npos &&
                    svg.find("CHECKPOINT 2/4 // observe &amp; compare // White "
                             "to move") != std::string::npos,
                "title-adjacent status reports moves, phase, and turn");
    suite.check(svg.find("The centre &lt;&amp;&gt; &quot;test&quot;&apos;s") !=
                        std::string::npos &&
                    svg.find("The centre <&>") == std::string::npos,
                "authored XML metacharacters are escaped everywhere");
    suite.check(svg.find("<image") == std::string::npos &&
                    svg.find(" href=") == std::string::npos &&
                    svg.find("url(") == std::string::npos &&
                    svg.find("@import") == std::string::npos,
                "the document has no external image, font, or style dependency");
    suite.check(svg.find("window.location.reload()") != std::string::npos &&
                    svg.find("window[\"setTimeout\"]") != std::string::npos,
                "a directly opened board refreshes without UI controls");
    suite.check(renderer.render(view) == svg,
                "identical views render byte-for-byte identically");

    std::ostringstream stream;
    renderer.draw(view, stream);
    suite.check(stream.str() == svg,
                "the stream and string APIs have one canonical rendering");
}

void test_blind_review_and_hostile_text(TestSuite& suite) {
    rook::ViewModel view = example_view();
    view.blind_review = true;
    view.title = "SECRET LESSON";
    view.checkpoint_id = "secret-checkpoint";
    view.phase = std::string("observe\x01broken", 14);
    const std::string svg = rook::SvgBoardRenderer{}.render(view);

    suite.check(svg.find("SECRET LESSON") == std::string::npos &&
                    svg.find("secret-checkpoint") == std::string::npos &&
                    svg.find("ROOK // blind retrieval") != std::string::npos,
                "blind review masks title and checkpoint metadata");
    suite.check(svg.find("&#xfffd;") == std::string::npos,
                "masked review phase cannot leak malformed authored text");

    view.blind_review = false;
    view.title = std::string("broken\x01title", 12);
    const std::string sanitised = rook::SvgBoardRenderer{}.render(view);
    suite.check(sanitised.find("broken&#xfffd;title") != std::string::npos &&
                    sanitised.find('\x01') == std::string::npos,
                "invalid XML control bytes become replacement characters");
}

void test_atomic_writer(TestSuite& suite) {
    const rook::SvgBoardRenderer renderer;
    const rook::ViewModel view = example_view();
    const std::string expected = renderer.render(view);
    TemporaryDirectory directory;

    const auto output = directory.path() / "board.svg";
    write_fixture(output, "old incomplete board");
    renderer.write(view, output);
    suite.check(read_file(output) == expected,
                "file output atomically replaces an existing regular file");

    bool temporary_found = false;
    for (const auto& entry :
         std::filesystem::directory_iterator(directory.path())) {
        if (entry.path().filename().string().starts_with(".rook-svg-")) {
            temporary_found = true;
        }
    }
    suite.check(!temporary_found,
                "a successful atomic replacement leaves no temporary file");

    const auto protected_file = directory.path() / "protected.txt";
    const auto linked_output = directory.path() / "linked.svg";
    write_fixture(protected_file, "do not replace");
    std::filesystem::create_symlink(protected_file.filename(), linked_output);
    suite.expect_error([&] { renderer.write(view, linked_output); },
                       "a symbolic-link output path is rejected");
    suite.check(read_file(protected_file) == "do not replace" &&
                    std::filesystem::is_symlink(
                        std::filesystem::symlink_status(linked_output)),
                "symbolic-link rejection preserves its target and directory entry");

    suite.expect_error([&] { renderer.write(view, directory.path()); },
                       "a directory cannot be used as an output filename");
    suite.expect_error(
        [&] { renderer.write(view, directory.path() / "missing" / "board.svg"); },
        "the writer does not create an unrequested parent path");
    suite.expect_error([&] { renderer.write(view, {}); },
                       "an empty output path is rejected");
}

}  // namespace

int main() {
    TestSuite suite;
    test_document_and_board(suite);
    test_blind_review_and_hostile_text(suite);
    test_atomic_writer(suite);
    return suite.finish();
}
