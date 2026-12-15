#include "core/log_reader.h"
#include "log_table_model.h"
#include "main_window.h"
#include "parser/log_filter.h"

#include <QApplication>

#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    if (argc >= 3 && std::string(argv[1]) == "--selftest") {
        std::string search;
        if (argc == 5 && std::string(argv[3]) == "--search") {
            search = argv[4];
        } else if (argc != 3) {
            std::cerr << "Usage: LogManager --selftest <logfile> [--search <keyword>]\n";
            return 2;
        }

        const auto loaded = logmanager::LogReader::load_file(argv[2]);
        if (!loaded.ok) {
            std::cerr << "Failed to load log: " << loaded.error_message << '\n';
            return 1;
        }

        const auto filtered = logmanager::LogFilter::filter(
            loaded.parse_result.records, {}, search);
        LogTableModel model;
        model.setRecords(filtered);
        std::cout << "Rows: " << loaded.parse_result.records.size() << '\n';
        std::cout << "Filtered rows: " << model.rowCount() << '\n';
        if (model.rowCount() > 0) {
            std::cout << "First row: ";
            for (int column = 0; column < model.columnCount(); ++column) {
                if (column != 0) {
                    std::cout << " | ";
                }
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
