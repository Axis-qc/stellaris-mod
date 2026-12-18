#pragma once

#include <windows.h>
#include <stdarg.h>
#include <stdio.h>

/* 日志：追加写 <userdir>\logs\mod_loader.log，单文件超过 4 MB 时改名 .old 重开。 */
void log_init(const wchar_t* logdir);
void log_write(const wchar_t* fmt, ...);
void log_shutdown(void);
