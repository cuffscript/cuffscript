#pragma once

#include <filesystem>
#include <random>
#include <string>

// A folder in the system's place for temporary files that no other run of the tests has. It is not made here.
inline std::filesystem::path tempFolder(const std::string &name)
{
    std::random_device random;
    return std::filesystem::temp_directory_path() / (name + "_" + std::to_string(random()) + std::to_string(random() % 1000));
}
