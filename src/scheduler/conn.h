#ifndef SCHEDULER_CONN_H
#define SCHEDULER_CONN_H

enum conn_kind {
	CONN_NEW, // connected, hasn't said who it is yet
	CONN_CLIENT,
};

struct conn {
	bool used;
	int fd;
	enum conn_kind kind;
	char ip[INET_ADDRSTRLEN];
	char user[USERNAME_MAX_LEN + 1];
	uint8_t *in; // received bytes not handled yet
	size_t in_len;
	size_t in_cap;
};

extern struct conn conns[MAX_CONNECTIONS];

void conn_accept(int listen_fd);
void conn_read(struct conn *c);
void conn_close(struct conn *c);

#endif
