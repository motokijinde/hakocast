#include "repository/folder_repository.hpp"

int64_t FolderRepository::add(const std::string& path, const std::string& name, int64_t now) {
    auto s = db_.prepare("INSERT INTO root_folders(path, name, created_at) VALUES(?, ?, ?)");
    s.bind(path, name, now).run();
    return db_.lastInsertId();
}
void FolderRepository::remove(int64_t id) {
    db_.prepare("DELETE FROM root_folders WHERE id = ?").bind(id).run();
}
std::optional<RootFolder> FolderRepository::find(int64_t id) {
    auto s = db_.prepare("SELECT id, path, name FROM root_folders WHERE id = ?");
    s.bind(id);
    if (!s.step()) return std::nullopt;
    return RootFolder{s.i64(0), s.text(1), s.text(2)};
}
std::vector<RootFolder> FolderRepository::all() {
    std::vector<RootFolder> r;
    auto s = db_.prepare("SELECT id, path, name FROM root_folders ORDER BY name, id");
    while (s.step()) r.push_back({s.i64(0), s.text(1), s.text(2)});
    return r;
}
