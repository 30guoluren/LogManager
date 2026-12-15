#include "core/log_reader.h"
#include "log_table_model.h"
#include "main_window.h"
#include "parser/log_filter.h"
#include "parser/log_format.h"

#include <QApplication>

#include <iostream>
#include <fstream>
#include <sstream>
#include <optional>
#include <set>
#include <string>

namespace {

std::optional<logmanager::Level> parse_level(const std::string& text) {
    if (text == "TRACE") return logmanager::Level::trace;
    if (text == "DEBUG") return logmanager::Level::debug;
    if (text == "INFO") return logmanager::Level::info;
    if (text == "WARN") return logmanager::Level::warn;
    if (text == "ERROR") return logmanager::Level::error;
    if (text == "FATAL") return logmanager::Level::fatal;
    return std::nullopt;
}

}  // namespace

int main(int argc, char* argv[]) {
    if (argc >= 3 && std::string(argv[1]) == "--selftest") {
        std::string search;
        std::string format_option = "auto";
        std::string regex_pattern;
        std::vector<std::string> paths;
        std::optional<logmanager::Level> minimum_level;
        for (int i = 2; i < argc; ++i) {
            const std::string option(argv[i]);
            if (option == "--format" && i + 1 < argc) format_option = argv[++i];
            else if (option == "--regex" && i + 1 < argc) regex_pattern = argv[++i];
            else if (option == "--search" && i + 1 < argc) {
                search = argv[++i];
            } else if (option == "--level" && i + 1 < argc) {
                minimum_level = parse_level(argv[++i]);
                if (!minimum_level) {
                    std::cerr << "Invalid level. Use TRACE, DEBUG, INFO, WARN, ERROR, or FATAL.\n";
                    return 2;
                }
            } else if (!option.empty() && option[0] == '-') {
                std::cerr << "Invalid selftest option: " << option << '\n'; return 2;
            } else paths.push_back(option);
        }
        if (paths.empty() || (format_option != "auto" && format_option != "text" && format_option != "json" && format_option != "csv")) {
            std::cerr << "Usage: LogManager --selftest <files...> [--format auto|text|json|csv] [--regex <pattern>] [--search <keyword>] [--level <level>]\n";
            return 2;
        }
        logmanager::RegexFormat regex{regex_pattern, {{"timestamp", "timestamp"}, {"level", "level"}, {"module", "module"}, {"message", "message"}}};
        std::vector<logmanager::LogRecord> all_records;
        std::size_t total_parse_errors = 0;
        for (const auto& path : paths) {
            const auto selected_format = format_option == "auto" ? logmanager::detect_format(path) :
                (format_option == "json" ? logmanager::ParseFormat::Json : format_option == "csv" ? logmanager::ParseFormat::Csv : logmanager::ParseFormat::Text);
            logmanager::ParseResult parsed;
            if (!regex_pattern.empty()) {
                std::ifstream in(path, std::ios::binary);
                std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
                std::istringstream stream(bytes);
                parsed = logmanager::LogParser::parse_stream(stream, regex);
                if (!parsed.error_message.empty()) { std::cerr << parsed.error_message << '\n'; return 2; }
            } else {
                auto loaded = logmanager::LogReader::load_file(path, selected_format);
                if (!loaded.ok) { std::cerr << "Failed to load log: " << loaded.error_message << '\n'; continue; }
                parsed = std::move(loaded.parse_result);
            }
            total_parse_errors += parsed.error_count;
            for (auto& record : parsed.records) record.source_file = path;
            std::cout << "File: " << path << " | Rows: " << parsed.records.size() << '\n';
            all_records.insert(all_records.end(), parsed.records.begin(), parsed.records.end());
        }
        const auto levels = minimum_level
            ? logmanager::LogFilter::levels_at_or_above(*minimum_level)
            : std::set<logmanager::Level>{};
        const auto filtered = logmanager::LogFilter::filter(
            all_records, levels, search);
        LogTableModel model;
        model.setRecords(filtered);
        std::cout << "Rows: " << all_records.size() << '\n';
        std::cout << "Filtered rows: " << model.rowCount() << '\n';
        if (model.rowCount() > 0) {
            std::cout << "First row: ";
            for (int column = 0; column < model.columnCount(); ++column) {
                if (column != 0) std::cout << " | ";
                std::cout << model.data(model.index(0, column)).toString().toStdString();
            }
            std::cout << '\n';
        }
        if (!all_records.empty()) std::cout << "Source file: " << all_records.front().source_file << '\n';
        std::cout << "Parse errors: " << total_parse_errors << '\n';
        return 0;
    }

    QApplication application(argc, argv);
    MainWindow window;
    window.show();
    return application.exec();
}
