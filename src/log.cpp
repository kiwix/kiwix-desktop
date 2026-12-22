#include "log.h"

Log::Log(Level log_level, std::string filepath)
{
    _logfilePath = filepath;

    if(log_level >= Level::NONE && log_level <= Level::CRITICAL)
        _minLevel = log_level;
    else 
        _minLevel = Level::NONE;
    
    _terminalSink    = nullptr;
    _fileSink        = nullptr;
    _logHandle       = nullptr;

    _terminalSink = new spdlog::sinks::stdout_sink_mt();
    configureResource<spdlog::sinks::stdout_sink_mt>(*_terminalSink);

    //  Determine whether logs should print to a logfile as well as the terminal
    if(!std::empty(_logfilePath))
    {
        _fileSink = new spdlog::sinks::basic_file_sink_mt(_logfilePath, false);
        configureResource<spdlog::sinks::basic_file_sink_mt>(*_fileSink);

        spdlog::sinks_init_list sinks = {static_cast<spdlog::sink_ptr>(_terminalSink), static_cast<spdlog::sink_ptr>(_fileSink)};
        _logHandle = new spdlog::logger("logger", sinks);
    }
    else 
    {
        _logHandle = new spdlog::logger("logger", static_cast<spdlog::sink_ptr>(_terminalSink));
    }

    configureResource<spdlog::logger>(*_logHandle);
    this->debug("<-- Logger init");
};

void Log::info(const char *fmt, ...)
{
    //  Capture variatic inputs and format them using printf style formatting
    //  Note that va_list and va_start may only appear inside a function that has an ellipsis (...)
    va_list variaticArgs;
    va_start(variaticArgs, fmt);
    std::string out = format(fmt, variaticArgs);

    _logHandle->info(out);
    
    va_end(variaticArgs);
    return;
};

void Log::debug(const char *fmt, ...)
{
    va_list variaticArgs;
    va_start(variaticArgs, fmt);
    std::string out = format(fmt, variaticArgs);

    _logHandle->debug(out);
    
    va_end(variaticArgs);
    return;
};

void Log::warn(const char *fmt, ...)
{
    va_list variaticArgs;
    va_start(variaticArgs, fmt);
    std::string out = format(fmt, variaticArgs);

    _logHandle->warn(out);

    va_end(variaticArgs);
    return;
};

void Log::error(const char *fmt, ...)
{
    va_list variaticArgs;
    va_start(variaticArgs, fmt);
    std::string out = format(fmt, variaticArgs);

    _logHandle->error(out);

    va_end(variaticArgs);
    return;
};

void Log::critical(const char *fmt, ...)
{
    va_list variaticArgs;
    va_start(variaticArgs, fmt);
    std::string out = format(fmt, variaticArgs);

    _logHandle->critical(out);

    va_end(variaticArgs);    
    return;
};

std::string Log::format(const char *fmt, va_list &args)
{
    char *buffer = 0;
    std::string out = "";

    va_list arg_copy;
    va_copy(arg_copy, args);

    //  Determine the buffer size
    //  Add an additional byte for storing the null terminator
    int size = std::vsnprintf(NULL, 0, fmt, arg_copy) + 1;
    if(size > 0)
    {
        //  format arguments into string-out
        buffer = new char[size];
        std::vsnprintf(buffer, size, fmt, args);
    
        out = std::string(buffer, size - 1);
        delete[] buffer;
    }

    //  Finish the parsing of variatic arguments
    va_end(arg_copy);

    return out;
};

template<typename T> void Log::configureResource(T &spdlog_resource)
{
    //  Set log-level
    if(_minLevel == Level::NONE)
        spdlog_resource.set_level(spdlog::level::off);
    else
    {
        spdlog_resource.set_level(static_cast<spdlog::level::level_enum>(_minLevel));
    
        //  Format pattern output 
        //  I.e. [UTC datetime] [log-level]: input
        spdlog_resource.set_pattern("[%H:%M:%S %z] [%l]: %v");
    }
    
    return;
};

Log::~Log()
{   
    spdlog::drop_all();
    spdlog::shutdown();
    
    delete _terminalSink;
    if(!std::empty(_logfilePath)) delete _fileSink;
};

Log *logger = nullptr;
