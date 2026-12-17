#pragma once
#include <optional>
#include <vector>

#include "models.hpp"
#include "repository/database.hpp"

class FolderRepository {
public:
    explicit FolderRepository(Database& db) : db_(db) {}
    int64_t add(const std::string& path, const std::string& name, int64_t now);
    void remove(int64_t id);
    std::optional<RootFolder> find(int64_t id);
    std::vector<RootFolder> all();

private:
    Database& db_;
};
