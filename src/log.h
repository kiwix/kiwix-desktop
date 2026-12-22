#ifndef KIWIXLOG_H
#define KIWIXLOG_H

#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_sinks.h>
#include <spdlog/sinks/basic_file_sink.h>

#include <iostream>
#include <string>
#include <cstdarg>

class Log
{
    public:
        enum Level
        {
            NONE,
            DEBUG,
            INFO,
            WARN,
            ERROR,
            CRITICAL,
        };

        Log(Level log_level = Level::ERROR, std::string filepath = "");
        virtual ~Log();

        void info(const char *fmt, ...);
        void debug(const char *fmt, ...);
        void warn(const char *fmt, ...);
        void error(const char *fmt, ...);
        void critical(const char *fmt, ...);

    private:
        //  Facilitates the use of printf-style format string
        //  I.e. %s %d %f -- etc..
        //  Use this in favour of spdlog's own non-standard formatting syntax
        //  I.e. {0:s} {1:d} {2:3.2f} -- etc
        std::string format(const char *fmt, va_list &args);
        
        //  Setup log level and output pattern for spdlog::sinks and spdlog::loggers
        template<typename T> void configureResource(T &spdlog_resource);

        spdlog::sinks::stdout_sink_mt *_terminalSink;
        spdlog::sinks::basic_file_sink_mt *_fileSink;
        
        spdlog::logger *_logHandle;

        std::string _logfilePath;
        Level _minLevel;
};

extern Log *logger;

#endif  //  KIWIXLOG_H
