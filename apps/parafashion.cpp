#include <QApplication>
#include <QDesktopWidget>
#include <GL/glew.h>
#include "myglwidget.h"
#include <wrap/qt/anttweakbarMapper.h>
#include <QWindow>
#include <QTextStream>
#include <vcg/complex/algorithms/hole.h>
#include <clocale>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <param/stage_logger.h>
#include "xerror_limiter.h"

extern std::string pathDef,pathRef,pathFrames;
extern QGLWidget *my_window;

int main(int argc, char *argv[])
{
    //Use "." as decimal separator
    std::setlocale(LC_NUMERIC, "en_US.UTF-8");

    std::vector<const char *> positional;
    parafashion_log::RateLimitConfig log_cfg =
        parafashion_log::StageLogger::instance().rateLimitConfig();
    bool has_log_dir = false;
    std::string log_dir;
    bool has_log_cfg = false;
    bool has_console_level = false;
    parafashion_log::LogLevel console_level =
        parafashion_log::StageLogger::instance().consoleLevel();
    bool has_file_level = false;
    parafashion_log::LogLevel file_level =
        parafashion_log::StageLogger::instance().fileLevel();

    for (int i = 1; i < argc; ++i)
    {
        const char *arg = argv[i];
        if (std::strcmp(arg, "--log-dir") == 0)
        {
            if (i + 1 >= argc)
            {
                fprintf(stderr, "Missing value for --log-dir\n");
                return 1;
            }
            log_dir = argv[++i];
            has_log_dir = true;
        }
        else if (std::strncmp(arg, "--log-dir=", 10) == 0)
        {
            log_dir = arg + 10;
            has_log_dir = true;
        }
        else if (std::strcmp(arg, "--log-interval") == 0)
        {
            if (i + 1 >= argc)
            {
                fprintf(stderr, "Missing value for --log-interval\n");
                return 1;
            }
            char *endptr = nullptr;
            errno = 0;
            double val = std::strtod(argv[++i], &endptr);
            if (errno == 0 && endptr != argv[i] && *endptr == '\0')
            {
                log_cfg.interval_seconds = val;
                has_log_cfg = true;
            }
            else
            {
                fprintf(stderr, "Invalid --log-interval value: %s\n", argv[i]);
                return 1;
            }
        }
        else if (std::strncmp(arg, "--log-interval=", 15) == 0)
        {
            const char *val_str = arg + 15;
            char *endptr = nullptr;
            errno = 0;
            double val = std::strtod(val_str, &endptr);
            if (errno == 0 && endptr != val_str && *endptr == '\0')
            {
                log_cfg.interval_seconds = val;
                has_log_cfg = true;
            }
            else
            {
                fprintf(stderr, "Invalid --log-interval value: %s\n", val_str);
                return 1;
            }
        }
        else if (std::strcmp(arg, "--log-every") == 0)
        {
            if (i + 1 >= argc)
            {
                fprintf(stderr, "Missing value for --log-every\n");
                return 1;
            }
            char *endptr = nullptr;
            errno = 0;
            unsigned long long val = std::strtoull(argv[++i], &endptr, 10);
            if (errno == 0 && endptr != argv[i] && *endptr == '\0')
            {
                log_cfg.every_n = static_cast<std::size_t>(val);
                has_log_cfg = true;
            }
            else
            {
                fprintf(stderr, "Invalid --log-every value: %s\n", argv[i]);
                return 1;
            }
        }
        else if (std::strncmp(arg, "--log-every=", 12) == 0)
        {
            const char *val_str = arg + 12;
            char *endptr = nullptr;
            errno = 0;
            unsigned long long val = std::strtoull(val_str, &endptr, 10);
            if (errno == 0 && endptr != val_str && *endptr == '\0')
            {
                log_cfg.every_n = static_cast<std::size_t>(val);
                has_log_cfg = true;
            }
            else
            {
                fprintf(stderr, "Invalid --log-every value: %s\n", val_str);
                return 1;
            }
        }
        else if (std::strcmp(arg, "--log-console-level") == 0)
        {
            if (i + 1 >= argc)
            {
                fprintf(stderr, "Missing value for --log-console-level\n");
                return 1;
            }
            const char *val_str = argv[++i];
            if (parafashion_log::parseLogLevel(val_str, console_level))
            {
                has_console_level = true;
            }
            else
            {
                fprintf(stderr, "Invalid --log-console-level value: %s\n", val_str);
                return 1;
            }
        }
        else if (std::strncmp(arg, "--log-console-level=", 20) == 0)
        {
            const char *val_str = arg + 20;
            if (parafashion_log::parseLogLevel(val_str, console_level))
            {
                has_console_level = true;
            }
            else
            {
                fprintf(stderr, "Invalid --log-console-level value: %s\n", val_str);
                return 1;
            }
        }
        else if (std::strcmp(arg, "--log-file-level") == 0)
        {
            if (i + 1 >= argc)
            {
                fprintf(stderr, "Missing value for --log-file-level\n");
                return 1;
            }
            const char *val_str = argv[++i];
            if (parafashion_log::parseLogLevel(val_str, file_level))
            {
                has_file_level = true;
            }
            else
            {
                fprintf(stderr, "Invalid --log-file-level value: %s\n", val_str);
                return 1;
            }
        }
        else if (std::strncmp(arg, "--log-file-level=", 17) == 0)
        {
            const char *val_str = arg + 17;
            if (parafashion_log::parseLogLevel(val_str, file_level))
            {
                has_file_level = true;
            }
            else
            {
                fprintf(stderr, "Invalid --log-file-level value: %s\n", val_str);
                return 1;
            }
        }
        else
        {
            positional.push_back(arg);
        }
    }

    if (has_log_dir)
    {
        parafashion_log::StageLogger::instance().setLogDir(log_dir);
    }
    if (has_log_cfg)
    {
        parafashion_log::StageLogger::instance().setRateLimitConfig(log_cfg);
    }
    if (has_console_level)
    {
        parafashion_log::StageLogger::instance().setConsoleLevel(console_level);
    }
    if (has_file_level)
    {
        parafashion_log::StageLogger::instance().setFileLevel(file_level);
    }

    if (positional.empty())
    {
        fprintf(stderr,
                "Usage: %s [--log-dir <dir>] [--log-interval <sec>] [--log-every <N>] "
                "[--log-console-level <level>] [--log-file-level <level>] "
                "<deformed_mesh> [ref_mesh] [frames]\n",
                argv[0]);
        return 1;
    }

    QApplication app(argc, argv);
    EnableXErrorLimiter();

    QWindow dummy;
    QString def_string = QString("GLOBAL fontscaling=%1").arg((int)dummy.devicePixelRatio());
    TwDefine(def_string.toStdString().c_str());
    parafashion_log::logDebug(def_string.toStdString());

    // Set functions to handle string copy
    TwCopyCDStringToClientFunc(CopyCDStringToClient);
    TwCopyStdStringToClientFunc(CopyStdStringToClient);

    if( !TwInit(TW_OPENGL, NULL) )
    {
        const char *tw_err = TwGetLastError();
        parafashion_log::logError(
            std::string("AntTweakBar initialization failed: ") + (tw_err ? tw_err : "unknown"));
        return 1;
    }

    pathDef=std::string(positional[0]);
    parafashion_log::logInfo("Loading Deformed Mesh " + pathDef);

    if (positional.size()>1)
        pathRef=std::string(positional[1]);
    else pathRef = pathDef;
    parafashion_log::logInfo("Loading Reference Mesh " + pathRef);

    if (positional.size()>2)
    {
        pathFrames=std::string(positional[2]);
        parafashion_log::logInfo("Loading Frames " + pathFrames);
    }

    MyGLWidget window;
    my_window=&window;
    window.show();
    return app.exec();
}
