#include "core/log_reader.h"
#include "log_table_model.h"
#include "main_window.h"
#include "parser/log_filter.h"

#include <QApplication>

#include <iostream>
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
        std::optional<logmanager::Level> minimum_level;
        for (int i = 3; i < argc; ++i) {
            const std::string option(argv[i]);
            if (option == "--search" && i + 1 < argc) {
                search = argv[++i];
            } else if (option == "--level" && i + 1 < argc) {
                minimum_level = parse_level(argv[++i]);
                if (!minimum_level) {
                    std::cerr << "Invalid level. Use TRACE, DEBUG, INFO, WARN, ERROR, or FATAL.\n";
                    return 2;
                }
            } else {
                std::cerr << "Usage: LogManager --selftest <logfile> [--search <keyword>] [--level <level>]\n";
                return 2;
            }
        }

        const auto loaded = logmanager::LogReader::load_file(argv[2]);
        if (!loaded.ok) {
            std::cerr << "Failed to load log: " << loaded.error_message << '\n';
            return 1;
        }

        const auto levels = minimum_level
            ? logmanager::LogFilter::levels_at_or_above(*minimum_level)
            : std::set<logmanager::Level>{};
        const auto filtered = logmanager::LogFilter::filter(
            loaded.parse_result.records, levels, search);
        LogTableModel model;
        model.setRecords(filtered);
        std::cout << "Rows: " << loaded.parse_result.records.size() << '\n';
        std::cout << "Filtered rows: " << model.rowCount() << '\n';
        if (model.rowCount() > 0) {
            std::cout << "First row: ";
            for (int column = 0; column < model.columnCount(); ++column) {
                if (column != 0) std::cout << " | ";
                std::cout << model.data(model.index(0, column)).toString().toStdString();
            }
            std::cout << '\n';
        }
        std::cout << "Parse errors: " << loaded.parse_result.error_count << '\n';
        return 0;
    }

    QApplication application(argc, argv);
    MainWindow window;
    window.show();
    return application.exec();
}
