#ifndef SCHEDULER_COMMANDS_H
#define SCHEDULER_COMMANDS_H

// include sorting puts this header before conn.h
struct conn;

void cmd_nodes(struct conn *c);

#endif
