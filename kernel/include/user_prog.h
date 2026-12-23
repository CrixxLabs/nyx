#ifndef NYX_USER_PROG_H
#define NYX_USER_PROG_H

/* Spawns Ring 3 `user_hello` (CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ).
 * Returns PID (>= 1) or -1 on failure. */
int user_spawn_hello(void);

/* Spawns Ring 3 `user_rogue` (CAP_CONSOLE only) to demonstrate capability denial.
 * Returns PID (>= 1) or -1 on failure. */
int user_spawn_rogue(void);

/* Spawns Ring 3 `user_net_rogue` (CAP_CONSOLE only) to test CAP_NET enforcement. */
int user_spawn_net_rogue(void);

#endif /* NYX_USER_PROG_H */
