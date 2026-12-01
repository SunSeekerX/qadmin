#pragma once
#include <winsock2.h>
#include <process.h>
#define getpid _getpid
#define _SC_PAGESIZE 30
long sysconf(int name);
