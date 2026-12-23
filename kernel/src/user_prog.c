#include "user_prog.h"
#include "sched.h"
#include "caps.h"

extern const uint8_t user_hello_blob_start[];
extern const uint8_t user_hello_blob_end[];

extern const uint8_t user_rogue_blob_start[];
extern const uint8_t user_rogue_blob_end[];

extern const uint8_t user_net_rogue_blob_start[];
extern const uint8_t user_net_rogue_blob_end[];

int user_spawn_hello(void) {
    size_t size = (size_t)(user_hello_blob_end - user_hello_blob_start);
    uint64_t caps = CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ;
    return task_create_user("user_hello", user_hello_blob_start, size, caps);
}

int user_spawn_rogue(void) {
    size_t size = (size_t)(user_rogue_blob_end - user_rogue_blob_start);
    uint64_t caps = CAP_CONSOLE;
    return task_create_user("user_rogue", user_rogue_blob_start, size, caps);
}

int user_spawn_net_rogue(void) {
    size_t size = (size_t)(user_net_rogue_blob_end - user_net_rogue_blob_start);
    uint64_t caps = CAP_CONSOLE;
    return task_create_user("net_rogue", user_net_rogue_blob_start, size, caps);
}
