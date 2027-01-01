#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace lt {

class DefinitionFiles {
public:
    // game_dir: the folder holding stormworks64.exe.
    explicit DefinitionFiles(const std::filesystem::path& game_dir);
    std::string read(const std::string& definition_name) const; // "" if not found
    const std::vector<std::filesystem::path>& folders() const { return folders_; }

private:
    std::vector<std::filesystem::path> folders_;
};

} // namespace lt
