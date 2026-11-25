#include "scheduler.h"

static void handle_hello(struct conn *c, struct reader *r) {
	char user[USERNAME_MAX_LEN + 1];

	if (!reader_str(r, user, sizeof(user)) || !username_valid(user)) {
		log_line("Closing connection from %s: invalid login", c->ip);
		conn_close(c);
		return;
	}

	c->kind = CONN_CLIENT;
	strcpy(c->user, user);
	log_line("Client '%s' logged in from %s", c->user, c->ip);
	conn_send(c, MSG_HELLO_OK, NULL, 0);
}

void handle_message(struct conn *c, uint32_t type, struct reader *r) {
	if (c->kind == CONN_NEW) {
		if (type == MSG_HELLO) {
			handle_hello(c, r);
		} else {
			log_line("Closing connection from %s: first message must be a login, got type %u", c->ip, type);
			conn_close(c);
		}
		return;
	}

	log_line("Ignoring unexpected message type %u from client '%s'", type, c->user);
}
