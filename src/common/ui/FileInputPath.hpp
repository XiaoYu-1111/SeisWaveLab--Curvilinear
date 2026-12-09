#pragma once
#include <filesystem>
#include <algorithm>
#include <string>
#include <string_view>

namespace SeisWave::Ui {
enum class FilePathIssue {
    None,
    Missing,
    Invalid,
    MissingFilename,
    DriveRelative,
    EscapesOutput,
    ReservedName
};
struct FileInputPath {
    std::filesystem::path value;
    FilePathIssue issue{FilePathIssue::None};
    explicit operator bool() const { return issue == FilePathIssue::None; }
    const char *message(bool chinese) const {
        switch (issue) {
        case FilePathIssue::Missing:
            return chinese ? "请先填写或选择文件路径。" : "Choose a file path first.";
        case FilePathIssue::Invalid:
            return chinese ? "文件路径无效，请检查文字编码和引号。"
                           : "Invalid file path; check encoding and quotes.";
        case FilePathIssue::MissingFilename:
            return chinese ? "请指定文件名，不能只填写目录。"
                           : "Specify a file name, not only a directory.";
        case FilePathIssue::DriveRelative:
            return chinese ? "请使用完整绝对路径，或不含盘符的相对路径。"
                           : "Use an absolute path or a relative path without a drive letter.";
        case FilePathIssue::EscapesOutput:
            return chinese ? "相对输出路径不能离开默认输出目录；其他位置请使用绝对路径。"
                           : "Relative output must stay in the default output folder; use an "
                             "absolute path for another location.";
        case FilePathIssue::ReservedName:
            return chinese ? "文件名是 Windows 设备保留名（如 CON、NUL），请更换文件名。"
                           : "This is a reserved Windows device name (such as CON or NUL); choose "
                             "another file name.";
        case FilePathIssue::None:
            return "";
        }
        return "";
    }
};
// Accept Explorer/PowerShell copied paths, including paired quotes and outer whitespace.
inline FileInputPath parseFileInputPath(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {{}, FilePathIssue::Missing};
    text = text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
    if ((text.front() == '"' || text.front() == '\'') &&
        (text.size() < 2 || text.front() != text.back()))
        return {{}, FilePathIssue::Invalid};
    if (text.size() >= 2 && ((text.front() == '"' && text.back() == '"') ||
                             (text.front() == '\'' && text.back() == '\'')))
        text = text.substr(1, text.size() - 2);
    if (text.empty() || text.find_first_not_of(" \t\r\n") == std::string_view::npos)
        return {{}, FilePathIssue::Missing};
    if (text.find('\0') != std::string_view::npos)
        return {{}, FilePathIssue::Invalid};
#ifdef _WIN32
    if (std::any_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == '"'; }))
        return {{}, FilePathIssue::Invalid};
#endif
    try {
        const auto *begin = reinterpret_cast<const char8_t *>(text.data());
        std::filesystem::path value(std::u8string(begin, begin + text.size()));
        if (value.has_root_name() && !value.is_absolute())
            return {{}, FilePathIssue::DriveRelative};
        return {std::move(value), FilePathIssue::None};
    } catch (const std::exception &) {
        return {{}, FilePathIssue::Invalid};
    }
}
inline FileInputPath outputFileInputPath(std::string_view text, const std::filesystem::path &folder,
                                         const std::filesystem::path &extension) {
    auto result = parseFileInputPath(text);
    if (!result)
        return result;
    auto value = result.value;
    if (value.filename().empty() || value.filename() == "." || value.filename() == "..")
        return {{}, FilePathIssue::MissingFilename};
#ifdef _WIN32
    auto device = value.filename().native();
    device.resize(device.find(L'.') == std::wstring::npos ? device.size() : device.find(L'.'));
    while (!device.empty() && device.back() == L' ')
        device.pop_back();
    for (auto &c : device)
        if (c >= L'a' && c <= L'z')
            c -= L'a' - L'A';
    const bool numbered = device.size() == 4 && device[3] >= L'1' && device[3] <= L'9' &&
                          (device.substr(0, 3) == L"COM" || device.substr(0, 3) == L"LPT");
    if (device == L"CON" || device == L"NUL" || device == L"PRN" || device == L"AUX" ||
        device == L"CONIN$" || device == L"CONOUT$" || numbered)
        return {{}, FilePathIssue::ReservedName};
#endif
    if (value.is_relative()) {
        auto root = std::filesystem::absolute(folder).lexically_normal();
        // A trailing separator is an empty path component, not a subdirectory.
        if (root.filename().empty() && root.has_relative_path())
            root = root.parent_path();
        value = (root / value).lexically_normal();
        auto target = value.begin();
        for (const auto &part : root) {
            if (target == value.end() || *target != part)
                return {{}, FilePathIssue::EscapesOutput};
            ++target;
        }
    }
    if (value.extension().empty())
        value += extension;
    return {std::move(value), FilePathIssue::None};
}
} // namespace SeisWave::Ui
