#pragma once
#include <chrono>
#include <ctime>
#include <deque>
#include <string>
#include <string_view>

namespace SeisWave::Ui {
enum class FeedbackSeverity { Info, Success, Warning, Error };
struct FeedbackEntry {
    std::chrono::system_clock::time_point time;
    FeedbackSeverity severity{};
    std::string action, message;
};
inline std::string feedbackTimeText(std::chrono::system_clock::time_point time,
                                    bool withDate = false) {
    const auto value = std::chrono::system_clock::to_time_t(time);
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &value) != 0)
        return "--:--:--";
#else
    if (!localtime_r(&value, &local))
        return "--:--:--";
#endif
    char text[32]{};
    std::strftime(text, sizeof(text), withDate ? "%Y-%m-%d %H:%M:%S" : "%H:%M:%S", &local);
    return text;
}
// UI-thread owned, bounded history. Does not write files or hold solver state.
class FeedbackLog {
    std::deque<FeedbackEntry> entries_;
    std::size_t limit_{100};

  public:
    void post(FeedbackSeverity severity, std::string action, std::string message) {
        if (entries_.size() == limit_)
            entries_.pop_front();
        entries_.push_back(
            {std::chrono::system_clock::now(), severity, std::move(action), std::move(message)});
    }
    const std::deque<FeedbackEntry> &entries() const { return entries_; }
    void clear() { entries_.clear(); }
    std::string text() const {
        std::string result;
        for (const auto &entry : entries_) {
            const char *severity = entry.severity == FeedbackSeverity::Error     ? "ERROR"
                                   : entry.severity == FeedbackSeverity::Warning ? "WARN"
                                   : entry.severity == FeedbackSeverity::Success ? "OK"
                                                                                 : "INFO";
            result += "[" + feedbackTimeText(entry.time, true) + "] [" + severity + "] " +
                      entry.action + ": " + entry.message + "\n";
        }
        return result;
    }
};
} // namespace SeisWave::Ui
