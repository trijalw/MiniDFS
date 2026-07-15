#include "logger.h"
#include <iostream>
#include <chrono>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

Logger& Logger::get_instance() {
    static Logger instance;
    return instance;
}

Logger::~Logger() {
    if (m_log_file.is_open()) {
        m_log_file.close();
    }
}

void Logger::init(const std::string& log_filepath) {
    PortableLockGuard lock(m_mutex);
    m_filepath = log_filepath;
    
    // Ensure parent directory exists
    size_t last_slash = log_filepath.find_last_of("/\\");
    if (last_slash != std::string::npos) {
        std::string dir = log_filepath.substr(0, last_slash);
#ifdef _WIN32
        _mkdir(dir.c_str());
#else
        mkdir(dir.c_str(), 0777);
#endif
    }

    m_log_file.open(log_filepath, std::ios::out | std::ios::app);
}

void Logger::log(LogLevel level, const std::string& message) {
    PortableLockGuard lock(m_mutex);
    
    std::string timestamp = get_current_time();
    std::string level_str = level_to_string(level);
    
    std::stringstream ss;
    ss << "[" << timestamp << "] [" << level_str << "] [TID:" << portable_get_thread_id() << "] " << message;
    std::string log_msg = ss.str();

    // Print to console (stdout/stderr depending on severity)
    if (level == LogLevel::ERROR) {
        std::cerr << log_msg << std::endl;
    } else {
        std::cout << log_msg << std::endl;
    }

    // Write to file if open
    if (m_log_file.is_open()) {
        m_log_file << log_msg << std::endl;
    }
}

void Logger::info(const std::string& message) { log(LogLevel::INFO, message); }
void Logger::warn(const std::string& message) { log(LogLevel::WARNING, message); }
void Logger::error(const std::string& message) { log(LogLevel::ERROR, message); }
void Logger::debug(const std::string& message) { log(LogLevel::DEBUG, message); }

std::string Logger::get_current_time() {
    auto now = std::chrono::system_clock::now();
    auto time_t_now = std::chrono::system_clock::to_time_t(now);
    
    // Safe standard localtime (under mutex in log())
    struct tm* time_info = std::localtime(&time_t_now);

    std::stringstream ss;
    if (time_info) {
        ss << std::put_time(time_info, "%Y-%m-%d %H:%M:%S");
    } else {
        ss << "UNKNOWN_TIME";
    }
    return ss.str();
}

std::string Logger::level_to_string(LogLevel level) {
    switch (level) {
        case LogLevel::INFO:    return "INFO";
        case LogLevel::WARNING: return "WARN";
        case LogLevel::ERROR:   return "ERROR";
        case LogLevel::DEBUG:   return "DEBUG";
        default:                return "UNKNOWN";
    }
}
