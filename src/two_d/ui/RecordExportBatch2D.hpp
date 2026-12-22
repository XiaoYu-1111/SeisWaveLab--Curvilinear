#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace SeisWave::Ui {
// Stage every component on the destination volume. Rename only after all writers
// succeed. This handles I/O failures, not a power loss between filesystem calls.
template<class Write>
bool publishRecords(const std::vector<std::filesystem::path> &files, bool replace,
                    Write write, std::string &error) {
    namespace fs = std::filesystem;
    if (files.empty()) { error = "Empty record batch"; return false; }
    std::error_code ec;
    const auto parent = files.front().parent_path();
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto &file = files[i];
        const auto type = fs::symlink_status(file, ec).type();
        if (file.parent_path() != parent ||
            (type != fs::file_type::not_found && !(replace && type == fs::file_type::regular))) {
            error = "Invalid or protected record destination";
            return false;
        }
        for (std::size_t j = 0; j < i; ++j)
            if (files[j] == file || fs::equivalent(files[j], file, ec)) {
                error = "Duplicate record destinations";
                return false;
            }
    }
    fs::path dir;
    for (unsigned n = 0; n < 1024; ++n) {
        dir = parent / (".seis-records-" + std::to_string(n));
        if (fs::create_directory(dir, ec)) break;
        if (ec || n == 1023) {
            error = ec ? ec.message() : "No free record staging directory";
            return false;
        }
    }
    const auto staged = [&](std::size_t i) { return dir / (std::to_string(i) + ".sgy"); };
    const auto backup = [&](std::size_t i) { return dir / (std::to_string(i) + ".bak"); };
    std::size_t published = 0;
    std::vector<bool> moved(files.size());
    bool ok = true;
    try {
        for (std::size_t i = 0; i < files.size(); ++i)
            if (!write(i, staged(i))) { ok = false; break; }
        while (ok && published < files.size()) {
            const auto i = published;
            const auto &to = files[i];
            const auto type = fs::symlink_status(to, ec).type();
            if (type != fs::file_type::not_found) {
                if (!replace || type != fs::file_type::regular) {
                    error = "Record destination changed during export";
                    ok = false;
                    break;
                }
                fs::rename(to, backup(i));
                moved[i] = true;
            }
            fs::rename(staged(i), to);
            ++published;
        }
    } catch (const std::exception &e) {
        ok = false;
        error = e.what();
    }
    bool retained = false;
    for (std::size_t i = files.size(); i-- > 0;) {
        if (!ok && i < published) {
            fs::remove(files[i], ec);
            retained |= bool(ec);
        }
        if (moved[i]) {
            if (ok) fs::remove(backup(i), ec);
            else fs::rename(backup(i), files[i], ec);
            retained |= bool(ec);
        }
        fs::remove(staged(i), ec);
    }
    fs::remove(dir, ec);
    if (retained || ec) {
        const auto path = dir.u8string();
        error += "\nCheck recovery folder / 请检查恢复目录 " +
                 std::string(reinterpret_cast<const char *>(path.data()), path.size());
        return false;
    }
    return ok;
}
} // namespace SeisWave::Ui
