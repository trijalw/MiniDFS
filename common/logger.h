#ifndef LOGGER_H
#define LOGGER_H

#include <string>
#include <fstream>
#include "portable_threads.h"

#ifdef ERROR
#undef ERROR
#endif

enum class LogLevel {
    INFO,
    WARNING,
    ERROR,
    DEBUG
};

class Logger {
public:
    static Logger& get_instance();
    
    void init(const std::string& log_filepath);
    void log(LogLevel level, const std::string& message);
    
    // Helper shortcuts
    void info(const std::string& message);
    void warn(const std::string& message);
    void error(const std::string& message);
    void debug(const std::string& message);

private:
    Logger() = default;
    ~Logger();
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    std::string get_current_time();
    std::string level_to_string(LogLevel level);

    PortableMutex m_mutex;
    std::ofstream m_log_file;
    std::string m_filepath;
};

#endif // LOGGER_H
