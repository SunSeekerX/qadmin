#pragma once
/* Test-target portability declarations for existing C modules, not replacement business logic. */
#include <winsock2.h>
#define __attribute__(x)
#define __thread __declspec(thread)
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
