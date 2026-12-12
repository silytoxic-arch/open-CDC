#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void interrupt(const char* destination, const char* phase) {
    const char* name = getenv("OPENCDC_TEST_INTERRUPT_DESTINATION");
    const char* requested = getenv("OPENCDC_TEST_INTERRUPT_PHASE");
    if (name && requested && strcmp(name, destination) == 0 && strcmp(phase, requested) == 0)
        kill(getpid(), SIGKILL);
}

static int replace(int fromDir, const char* from, int toDir, const char* to) {
    interrupt(to, "before");
    const int result = renameat(fromDir, from, toDir, to);
    if (result == 0)
        interrupt(to, "after");
    return result;
}

static int replaceWithFlags(int fromDir, const char* from, int toDir, const char* to, unsigned int flags) {
    interrupt(to, "before");
    const int result = renameatx_np(fromDir, from, toDir, to, flags);
    if (result == 0)
        interrupt(to, "after");
    return result;
}

__attribute__((used, section("__DATA,__interpose"))) static const void* replacements[][2] = {
    {(const void*)replace, (const void*)renameat},
    {(const void*)replaceWithFlags, (const void*)renameatx_np},
};
