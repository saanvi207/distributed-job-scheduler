#include "scheduler.h"

struct conn conns[MAX_CONNECTIONS];

void conn_accept(int listen_fd) {
	struct sockaddr_in addr;
	socklen_t addr_len = sizeof(addr);

	int fd = accept(listen_fd, (struct sockaddr *)&addr, &addr_len);
	if (fd < 0)
		return;

	char ip[INET_ADDRSTRLEN] = "?";
	inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));

	struct conn *c = NULL;
	for (int i = 0; i < MAX_CONNECTIONS; i++) {
		if (!conns[i].used) {
			c = &conns[i];
			break;
		}
	}
	if (c == NULL) {
		log_line("Refusing connection from %s: all %d connection slots are in use", ip, MAX_CONNECTIONS);
		close(fd);
		return;
	}

	// one slow peer must never block the whole scheduler
	int flags = fcntl(fd, F_GETFL, 0);
	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
		log_line("Error: cannot make the connection from %s non-blocking: %s", ip, strerror(errno));
		close(fd);
		return;
	}

	memset(c, 0, sizeof(*c));
	c->used = true;
	c->fd = fd;
	c->kind = CONN_NEW;
	strcpy(c->ip, ip);
}

static bool append_input(struct conn *c, const uint8_t *data, size_t n) {
	if (c->in_len + n > c->in_cap) {
		size_t cap = c->in_cap ? c->in_cap : 65536;
		while (cap < c->in_len + n)
			cap *= 2;
		uint8_t *grown = realloc(c->in, cap);
		if (grown == NULL)
			return false;
		c->in = grown;
		c->in_cap = cap;
	}
	memcpy(c->in + c->in_len, data, n);
	c->in_len += n;
	return true;
}

void conn_read(struct conn *c) {
	uint8_t chunk[65536];

	ssize_t n = read(c->fd, chunk, sizeof(chunk));
	if (n < 0) {
		// EWOULDBLOCK is the same value as EAGAIN on Linux and macOS
		if (errno == EAGAIN || errno == EINTR)
			return;
		conn_close(c);
		return;
	}
	if (n == 0) {
		conn_close(c);
		return;
	}

	if (!append_input(c, chunk, (size_t)n)) {
		log_line("Error: out of memory reading from %s", c->ip);
		conn_close(c);
		return;
	}

	size_t done = 0;
	while (c->in_len - done >= MSG_HEADER_SIZE) {
		struct reader hdr;
		reader_init(&hdr, c->in + done, MSG_HEADER_SIZE);
		uint32_t type = reader_u32(&hdr);
		uint32_t len = reader_u32(&hdr);

		if (len > MSG_MAX_PAYLOAD) {
			log_line("Closing connection from %s: message of %u bytes is over the limit", c->ip, len);
			conn_close(c);
			return;
		}
		if (c->in_len - done - MSG_HEADER_SIZE < len)
			break;

		struct reader body;
		reader_init(&body, c->in + done + MSG_HEADER_SIZE, len);
		done += MSG_HEADER_SIZE + len;

		handle_message(c, type, &body);
		if (!c->used)
			return;
	}

	memmove(c->in, c->in + done, c->in_len - done);
	c->in_len -= done;
}

void conn_close(struct conn *c) {
	if (c->kind == CONN_CLIENT)
		log_line("Client '%s' disconnected", c->user);

	close(c->fd);
	free(c->in);
	memset(c, 0, sizeof(*c));
}
