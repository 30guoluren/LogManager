#include "core/log_reader.h"
#include "core/encoding.h"
#include "core/file_tailer.h"
#include "core/log_monitor.h"
#include "core/directory_monitor.h"
#include "core/log_data_source.h"
#include "core/native_path.h"
#include "analysis/message_template.h"
#include "storage/sql_log_source.h"
#include "storage/log_storage.h"
#include "log_table_model.h"
#include "main_window.h"
#include "parser/log_filter.h"
#include "parser/log_format.h"

#include <QApplication>
#include <QCoreApplication>
#include <QTimer>

#include <iostream>
#include <chrono>
#include <fstream>
#include <sstream>
#include <optional>
#include <set>
#include <string>
#include <filesystem>
#include <thread>
#include <iomanip>
#include <ctime>
#include <unordered_set>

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
    if (argc == 3 && std::string(argv[1]) == "--cluster-smoke") {
        logmanager::LogStorage storage(argv[2]);
        if (const auto error = storage.init(); !error.empty()) {
            std::cerr << error << '\n';
            return 1;
        }
        std::unordered_set<std::string> templates;
        std::size_t scanned = 0;
        std::string error;
        const auto rows = storage.for_each_filtered({}, [&](std::int64_t, std::string_view message) {
            templates.insert(logmanager::normalize_message_template(message));
            ++scanned;
            return scanned < logmanager::kMessageTemplateClusterScanLimit;
        }, &error);
        if (!error.empty()) {
            std::cerr << error << '\n';
            return 1;
        }
        std::cout << "cluster-smoke: " << rows << " rows -> " << templates.size() << " templates\n";
        return rows > 0 && templates.size() < rows ? 0 : 1;
    }
    if ((argc == 3 || argc == 4) && std::string(argv[1]) == "--trend") {
        int minutes = 60;
        if (argc == 4) { try { minutes = std::stoi(argv[3]); } catch (...) { minutes = 0; } }
        if (minutes <= 0) { std::cerr << "Usage: LogManager --trend <db-path> [minutes]\n"; return 2; }
        logmanager::LogStorage storage(argv[2]);
        if (const auto error=storage.init(); !error.empty()) { std::cerr << error << '\n'; return 1; }
        const auto end=std::chrono::system_clock::now();
        const auto start=end-std::chrono::minutes(minutes);
        const auto stamp=[](auto time) {
            const auto t=std::chrono::system_clock::to_time_t(time);
            std::tm value{};
#ifdef _WIN32
            localtime_s(&value,&t);
#else
            localtime_r(&t,&value);
#endif
            char text[20]{}; std::strftime(text,sizeof(text),"%Y-%m-%d %H:%M",&value); return std::string(text); };
        std::string error; const auto rows=storage.level_counts_by_minute(stamp(start),stamp(end),&error);
        if(!error.empty()) { std::cerr << error << '\n'; return 1; }
        std::cerr << "window: " << stamp(start) << " .. " << stamp(end) << " (" << minutes << "m)\n";
        std::cout << std::left << std::setw(16) << "Minute" << std::right << std::setw(8) << "TRACE" << std::setw(8) << "DEBUG" << std::setw(8) << "INFO" << std::setw(8) << "WARN" << std::setw(8) << "ERROR" << std::setw(8) << "FATAL" << '\n';
        for(const auto& row:rows) { std::cout << std::left << std::setw(16) << std::get<0>(row); for(auto count:std::get<1>(row)) std::cout << std::right << std::setw(8) << count; std::cout << '\n'; }
        if (rows.empty()) std::cout << "(no rows in window)\n";
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--trace-smoke") {
        QApplication application(argc, argv);
        MainWindow window;
        if (!window.runTraceSmoke()) return 1;
        window.show();
        QTimer::singleShot(400, &application, &QCoreApplication::quit);
        const auto result = application.exec();
        if (!window.traceSmokeRenderOk()) {
            std::cerr << "trace-smoke: waterfall rendered blank or was not found\n";
            return 1;
        }
        std::cout << "trace-smoke: waterfall rendered and dialog closed under current Qt platform\n";
        return result;
    }
    if (argc == 4 && std::string(argv[1]) == "--selftest" && std::string(argv[2]) == "--perf") {
        using Clock = std::chrono::steady_clock;
        const std::filesystem::path file_path = logmanager::argv_path(argv[3]);
        const auto open_started = Clock::now();
        std::ifstream input(file_path, std::ios::binary);
        if (!input) {
            std::cerr << "Failed to open log file: " << file_path.string() << '\n';
            return 1;
        }
        std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        if (input.bad()) {
            std::cerr << "Error while reading log file: " << file_path.string() << '\n';
            return 1;
        }
        const auto decoded = logmanager::to_utf8(bytes);
        if (!decoded.mapped) {
            std::cerr << decoded.error_message << '\n';
            return 1;
        }

        std::istringstream stream(decoded.utf8);
        const auto parse_started = Clock::now();
        auto parsed = logmanager::LogParser::parse_stream(stream, logmanager::detect_format(file_path.string()));
        const auto parse_finished = Clock::now();
        for (auto& record : parsed.records) record.source_file = file_path.string();

        const auto db_path = file_path.string() + ".perf.db";
        logmanager::SqlLogSource source;
        const auto import_started = Clock::now();
        const auto import_error = source.init(db_path, parsed.records);
        const auto import_finished = Clock::now();
        if (!import_error.empty()) {
            std::cerr << "SQLite import failed: " << import_error << '\n';
            return 1;
        }

        source.apply_filter({}, "exception", {});
        const auto fts_started = Clock::now();
        const auto exception_count = source.filtered_count();
        const auto fts_finished = Clock::now();
        if (!source.error().empty()) {
            std::cerr << "FTS query failed: " << source.error() << '\n';
            return 1;
        }

        source.clear_filter();
        const auto fetch_started = Clock::now();
        const auto first_page = source.fetch_page(0, 64);
        const auto fetch_finished = Clock::now();
        if (!source.error().empty()) {
            std::cerr << "First page query failed: " << source.error() << '\n';
            return 1;
        }

        const auto millis = [](auto begin, auto end) {
            return std::chrono::duration<double, std::milli>(end - begin).count();
        };
        std::cout << "File bytes: " << bytes.size()
                  << "\nRows: " << parsed.records.size()
                  << "\nParse errors: " << parsed.error_count
                  << "\nRead/decode ms: " << millis(open_started, parse_started)
                  << "\nParse ms: " << millis(parse_started, parse_finished)
                  << "\nSQLite import ms: " << millis(import_started, import_finished)
                  << "\nOpen total ms: " << millis(open_started, import_finished)
                  << "\nFTS exception query ms: " << millis(fts_started, fts_finished)
                  << "\nFTS exception rows: " << exception_count
                  << "\nFirst fetch_page ms: " << millis(fetch_started, fetch_finished)
                  << "\nFirst page rows: " << first_page.size()
                  << "\nSQLite database: " << db_path << '\n';
        return 0;
    }
    if ((argc == 4 || argc == 5) && std::string(argv[1]) == "--tail-live") {
        int seconds = 0;
        try { seconds = std::stoi(argv[3]); } catch (...) { seconds = 0; }
        const bool use_rdcw = argc != 5 || std::string(argv[4]) != "--polling";
        if (argc == 5 && use_rdcw) { std::cerr << "Unknown tail-live option: " << argv[4] << '\n'; return 2; }
        if (seconds <= 0) { std::cerr << "Usage: LogManager --tail-live <file> <seconds> [--polling]\n"; return 2; }
        QCoreApplication application(argc, argv);
        logmanager::LogMonitor monitor;
        const auto db_path = (std::filesystem::temp_directory_path() / "logmanager-tail-live.db").string();
        if (!monitor.start(logmanager::argv_path(argv[2]), db_path,
                           logmanager::detect_format(argv[2]), std::nullopt, use_rdcw)) {
            std::cerr << "Unable to start monitor\n"; return 1;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        while (std::chrono::steady_clock::now() < deadline) {
            QCoreApplication::processEvents();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        monitor.stop();
        QCoreApplication::processEvents();
        std::cout << "Appended rows: " << monitor.appended_count()
                  << "\nParse errors: " << monitor.parse_error_count()
                  << "\nAverage append latency ms: " << monitor.average_append_latency_ms()
                  << "\nWatcher notifications: " << monitor.watcher_notification_count()
                  << "\nCapture latency samples: " << monitor.capture_latency_sample_count()
                  << "\nCapture latency P50 ms: " << monitor.percentile_capture_latency_ms(0.50)
                  << "\nCapture latency P95 ms: " << monitor.percentile_capture_latency_ms(0.95) << '\n';
        return 0;
    }
    if (argc >= 4 && argc <= 6 && std::string(argv[1]) == "--tail-live-dir") {
        int seconds = 0;
        try { seconds = std::stoi(argv[3]); } catch (...) { seconds = 0; }
        if (seconds <= 0) {
            std::cerr << "Usage: LogManager --tail-live-dir <dir> <seconds> [glob] [--polling]\n";
            return 2;
        }
        std::string glob = "*";
        bool use_rdcw = true;
        bool saw_glob = false;
        for (int i = 4; i < argc; ++i) {
            if (std::string(argv[i]) == "--polling") use_rdcw = false;
            else if (!saw_glob) { glob = argv[i]; saw_glob = true; }
            else { std::cerr << "Unknown tail-live-dir option: " << argv[i] << '\n'; return 2; }
        }
        QCoreApplication application(argc, argv);
        logmanager::MonitorSource source{logmanager::argv_path(argv[2]), glob, false};
        const auto paths = logmanager::enumerate(source);
        const auto format = paths.empty() ? logmanager::ParseFormat::Text
            : logmanager::detect_format(paths.front().string());
        logmanager::DirectoryMonitor monitor;
        std::size_t appended = 0;
        std::size_t added = 0;
        std::size_t removed = 0;
        QObject::connect(&monitor, &logmanager::DirectoryMonitor::rowsAppended,
                         [&appended](int count) { appended += static_cast<std::size_t>(count); });
        QObject::connect(&monitor, &logmanager::DirectoryMonitor::sourceChanged,
                         [&added, &removed](int new_count, int removed_count, const QString&) {
                             added += static_cast<std::size_t>(new_count);
                             removed += static_cast<std::size_t>(removed_count);
                         });
        QObject::connect(&monitor, &logmanager::DirectoryMonitor::monitorError,
                         [](const QString& error) { std::cerr << "Monitor error: " << error.toStdString() << '\n'; });
        const auto db_path = (std::filesystem::temp_directory_path() / "logmanager-tail-live-dir.db").string();
        if (!monitor.start(source, db_path, format, std::nullopt, use_rdcw)) {
            std::cerr << "Unable to start directory monitor\n"; return 1;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        while (std::chrono::steady_clock::now() < deadline) {
            QCoreApplication::processEvents();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        monitor.stop();
        QCoreApplication::processEvents();
        std::cout << "Appended rows: " << appended
                  << "\nParse errors: " << monitor.parse_error_count()
                  << "\nCapture latency samples: " << monitor.capture_latency_sample_count()
                  << "\nCapture latency P50 ms: " << monitor.percentile_capture_latency_ms(0.50)
                  << "\nCapture latency P95 ms: " << monitor.percentile_capture_latency_ms(0.95)
                  << "\nDirectory files added: " << added
                  << "\nDirectory files removed: " << removed << '\n';
        return 0;
    }
    if (argc == 4 && std::string(argv[1]) == "--tail") {
        std::size_t polls = 0;
        try {
            const std::string count(argv[3]);
            std::size_t parsed = 0;
            const auto value = std::stoull(count, &parsed);
            if (parsed != count.size()) throw std::invalid_argument("invalid count");
            polls = static_cast<std::size_t>(value);
        } catch (...) {
            std::cerr << "Usage: LogManager --tail <file> <polls>\n";
            return 2;
        }
        logmanager::FileTailer tailer;
        if (!tailer.Open(argv[2])) { std::cerr << "Unable to open file\n"; return 1; }
        const char* names[] = {"Added", "Truncated", "Replaced", "Unchanged", "OpenError"};
        for (std::size_t i = 0; i < polls; ++i) {
            const auto state = tailer.Poll();
            std::size_t lines = 0;
            for (const char ch : state.new_text) if (ch == '\n') ++lines;
            if (!state.new_text.empty() && state.new_text.back() != '\n') ++lines;
            std::cout << names[static_cast<int>(state.status)] << " lines=" << lines << '\n';
        }
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--open-bench") {
        using Clock = std::chrono::steady_clock;
        const auto t0 = Clock::now();
        auto loaded = logmanager::LogReader::load_file(argv[2], logmanager::detect_format(argv[2]));
        const auto t1 = Clock::now();
        if (!loaded.ok) { std::cerr << loaded.error_message << '\n'; return 1; }
        std::filesystem::create_directories("index_cache");
        const auto db = (std::filesystem::path("index_cache") / "open_bench.db").string();
        logmanager::SqlLogSource source;
        auto error = source.init(db, loaded.parse_result.records);
        const auto t2 = Clock::now();
        if (!error.empty()) { std::cerr << error << '\n'; return 1; }
        source.apply_filter({}, {}, {});
        const auto count = source.filtered_count();
        const auto t3 = Clock::now();
        const auto page = source.fetch_page(0, 64);
        const auto t4 = Clock::now();
        volatile std::size_t rows = 0;
        for (int i=0;i<50;++i) rows = source.filtered_count();
        const auto t5 = Clock::now();
        auto ms=[](auto a,auto b){return std::chrono::duration_cast<std::chrono::milliseconds>(b-a).count();};
        std::cout << "Read+parse ms: " << ms(t0,t1) << "\nImport ms: " << ms(t1,t2)
                  << "\nInitial count ms: " << ms(t2,t3) << "\nFirst fetch ms: " << ms(t3,t4)
                  << "\n50 rowCount ms: " << ms(t4,t5) << "\nRows: " << count << " page: " << page.size() << "\n";
        return rows == count ? 0 : 1;
    }
    if (argc == 3 && std::string(argv[1]) == "--trace-bench") {
        using Clock = std::chrono::steady_clock;
        auto loaded = logmanager::LogReader::load_file(argv[2], logmanager::detect_format(argv[2]));
        if (!loaded.ok) { std::cerr << loaded.error_message << '\n'; return 1; }
        std::filesystem::create_directories("index_cache");
        const auto db = (std::filesystem::path("index_cache") / "trace_bench.db").string();
        std::error_code ec;
        for (const char* suffix : {"", "-wal", "-shm"})
            std::filesystem::remove(db + suffix, ec);
        {
            logmanager::SqlLogSource source;
            const auto t0 = Clock::now();
            const auto error = source.init(db, loaded.parse_result.records);
            const auto t1 = Clock::now();
            if (!error.empty()) { std::cerr << error << '\n'; return 1; }
            auto ms = [](auto a, auto b) { return std::chrono::duration_cast<std::chrono::milliseconds>(b - a).count(); };
            std::cout << "Trace import ms: " << ms(t0, t1) << " rows: " << loaded.parse_result.records.size() << "\n";
            logmanager::LogStorage storage(db);
            std::string query_error;
            if (auto init_error = storage.init(); !init_error.empty()) { std::cerr << init_error << '\n'; return 1; }
            const auto distinct = storage.distinct_trace_count({}, {}, &query_error);
            // Pick the first trace with the most rows by probing trace 00..99; the
            // generator uses 100 distinct ids, so this is deterministic enough for a bench.
            const auto t2 = Clock::now();
            const auto rows = storage.query_by_trace("0000000f", 0, 10, &query_error);
            const auto t3 = Clock::now();
            if (!query_error.empty()) { std::cerr << query_error << '\n'; return 1; }
            auto ms2 = [](auto a, auto b) { return std::chrono::duration_cast<std::chrono::milliseconds>(b - a).count(); };
            std::cout << "query_by_trace(10 rows) ms: " << ms2(t2, t3) << " found: " << rows.size() << "\n"
                      << "distinct traces: " << distinct << " (100 expected)";
        }
        return 0;
    }
    if (argc == 6 && std::string(argv[1]) == "--archive") {
        auto loaded = logmanager::LogReader::load_file(argv[2], logmanager::detect_format(argv[2]));
        if (!loaded.ok) { std::cerr << loaded.error_message << '\n'; return 1; }
        const std::string db_path = "index_cache/archive_e2e.db";
        logmanager::LogStorage storage(db_path);
        auto error = storage.init();
        if (!error.empty()) { std::cerr << error << '\n'; return 1; }
        if (storage.count_total() == 0 && storage.import_records(loaded.parse_result.records, &error) != loaded.parse_result.records.size()) {
            std::cerr << error << '\n'; return 1;
        }
        const auto records = storage.export_range(argv[3], argv[4], &error);
        if (!error.empty()) { std::cerr << error << '\n'; return 1; }
        std::ofstream output(argv[5], std::ios::trunc);
        if (!output) { std::cerr << "Unable to create archive output\n"; return 1; }
        for (const auto& record : records) {
            output << record.timestamp << " [" << logmanager::level_name(record.level) << "] [" << record.module << "] " << record.message << '\n';
        }
        output.flush();
        if (!output) { std::cerr << "Unable to write archive output\n"; return 1; }
        output.close();
        if (!storage.delete_range(argv[3], argv[4], &error)) { std::cerr << error << '\n'; return 1; }
        std::cout << "Archived rows: " << records.size() << '\n';
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--index") {
        auto loaded = logmanager::LogReader::load_file(argv[2]);
        if (!loaded.ok) { std::cerr << loaded.error_message << '\n'; return 1; }
        std::filesystem::create_directories("index_cache");
        const auto db_path = (std::filesystem::path("index_cache") / (std::filesystem::path(argv[2]).stem().string()+".db")).string();
        logmanager::SqlLogSource source;
        const auto start = std::chrono::steady_clock::now();
        const auto error = source.init(db_path, loaded.parse_result.records);
        const auto imported = std::chrono::steady_clock::now();
        if (!error.empty()) { std::cerr << error << '\n'; return 1; }
        std::string query_error;
        logmanager::LogStorage storage(db_path);
        if (auto init_error = storage.init(); !init_error.empty()) { std::cerr << init_error << '\n'; return 1; }
        const auto query_start = std::chrono::steady_clock::now();
        const auto total = storage.count_total({}, {}, {}, &query_error);
        const auto exceptions = storage.count_total({}, "exception", {}, &query_error);
        const auto query_end = std::chrono::steady_clock::now();
        auto ms=[](auto a,auto b){return std::chrono::duration_cast<std::chrono::milliseconds>(b-a).count();};
        std::cout << "Import ms: " << ms(start,imported) << "\ncount_total: " << total
                  << "\nFTS exception hits: " << exceptions << "\nFTS query ms: " << ms(query_start,query_end) << '\n';
        return query_error.empty() ? 0 : 1;
    }
    if (argc == 3 && std::string(argv[1]) == "--bench") {
        using Clock = std::chrono::steady_clock;
        const auto start = Clock::now();
        auto loaded = logmanager::LogReader::load_file(argv[2]);
        const auto opened = Clock::now();
        if (!loaded.ok) { std::cerr << loaded.error_message << '\n'; return 1; }
        logmanager::MemoryLogSource source(std::move(loaded.parse_result.records));
        source.apply_filter(logmanager::LogFilter::levels_at_or_above(logmanager::Level::warn), {}, {});
        const auto filtered = Clock::now();
        const auto page = source.fetch_page(0, 64);
        const auto fetched = Clock::now();
        const auto elapsed = [](auto a, auto b) { return std::chrono::duration_cast<std::chrono::milliseconds>(b-a).count(); };
        std::cout << "打开耗时 ms: " << elapsed(start, opened) << "\n首次等级过滤耗时 ms: " << elapsed(opened, filtered)
                  << "\nfetch_page(0,64) 耗时 ms: " << elapsed(filtered, fetched) << "\nPage rows: " << page.size() << '\n';
        return 0;
    }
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
            logmanager::ParseFormat selected_format = logmanager::ParseFormat::Text;
            if (format_option == "auto") selected_format = logmanager::detect_format(path);
            else if (format_option == "json") selected_format = logmanager::ParseFormat::Json;
            else if (format_option == "csv") selected_format = logmanager::ParseFormat::Csv;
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
        LogTableModel model;
        auto source = std::make_shared<logmanager::MemoryLogSource>(std::move(all_records));
        source->apply_filter(levels, search, {});
        model.setDataSource(source);
        std::cout << "Rows: " << source->records().size() << '\n';
        std::cout << "Filtered rows: " << model.rowCount() << '\n';
        if (model.rowCount() > 0) {
            std::cout << "First row: ";
            for (int column = 0; column < model.columnCount(); ++column) {
                if (column != 0) std::cout << " | ";
                std::cout << model.data(model.index(0, column)).toString().toStdString();
            }
            std::cout << '\n';
        }
        if (!source->records().empty()) std::cout << "Source file: " << source->records().front().source_file << '\n';
        std::cout << "Parse errors: " << total_parse_errors << '\n';
        return 0;
    }

    QApplication application(argc, argv);
    MainWindow window;
    window.show();
    return QApplication::exec();
}
