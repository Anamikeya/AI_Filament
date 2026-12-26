#include "cpu_time.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

namespace aif {

#ifdef _WIN32
static double cpu_seconds(const FILETIME &kernel, const FILETIME &user)
{
	const auto ticks = [](const FILETIME &t) { return double(t.dwHighDateTime) * 4294967296.0 + double(t.dwLowDateTime); };
	return (ticks(kernel) + ticks(user)) * 1e-7;
}
double thread_seconds()
{
	FILETIME made, ended, kernel, user;
	return GetThreadTimes(GetCurrentThread(), &made, &ended, &kernel, &user) ? cpu_seconds(kernel, user) : 0;
}
double process_seconds()
{
	FILETIME made, ended, kernel, user;
	return GetProcessTimes(GetCurrentProcess(), &made, &ended, &kernel, &user) ? cpu_seconds(kernel, user) : 0;
}
#else
static double clock_seconds(clockid_t which)
{
	timespec t{};
	return clock_gettime(which, &t) == 0 ? double(t.tv_sec) + double(t.tv_nsec) * 1e-9 : 0;
}
double thread_seconds()
{
	return clock_seconds(CLOCK_THREAD_CPUTIME_ID);
}
double process_seconds()
{
	return clock_seconds(CLOCK_PROCESS_CPUTIME_ID);
}
#endif

} // namespace aif
