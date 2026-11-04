#ifndef LAB4_IPC_H
#define LAB4_IPC_H

#include <signal.h>
#include <stddef.h>
#include <sys/types.h>

enum map_state {
    MAP_INITIAL, MAP_READY, MAP_REQUEST, MAP_SAVED,
    MAP_SKIPPED, MAP_STOP, MAP_ERROR
};

struct shared_data {
    volatile sig_atomic_t state;
    long long number;
};

int ipc_setup_signals(void);
int ipc_prepare_exec(void);
int ipc_interrupted(void);
int ipc_close(int fd);
int ipc_unmap(struct shared_data *data);
struct shared_data *ipc_map(int fd);
int ipc_publish(struct shared_data *data, enum map_state state, pid_t peer);
int ipc_wait(struct shared_data *data, enum map_state unchanged,
             pid_t peer, int wait_for_parent);
int ipc_read_line(char *line, size_t capacity, int watch_child);
int ipc_parse_number(const char *line, long long *number);

#endif
