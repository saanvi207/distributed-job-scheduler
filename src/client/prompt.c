#include "client.h"

static const struct config *config;
static int sched_fd = -1;
static bool waiting = false; // a command was sent and its REPLY hasn't arrived yet
static char input[1024];
static size_t input_len = 0;

static void show_prompt(void) {
	printf("client> ");
	fflush(stdout);
}

// splits a line on spaces and tabs; returns the number of words, or -1 if there are more than max
static int split_words(char *line, char *words[], int max) {
	int n = 0;

	char *w = strtok(line, " \t\r");
	while (w != NULL) {
		if (n == max)
			return -1;
		words[n] = w;
		n++;
		w = strtok(NULL, " \t\r");
	}
	return n;
}

// returns true if it sent a command, which then waits for its reply
static bool run_command(char *line) {
	char *words[32];
	int n = split_words(line, words, (int)(sizeof(words) / sizeof(words[0])));

	if (n == 0)
		return false;
	if (n < 0) {
		printf("[Client] Too many words in the command.\n");
		return false;
	}

	if (strcmp(words[0], "nodes") == 0) {
		if (n != 1) {
			printf("[Client] Usage: nodes\n");
			return false;
		}
		// a failed send means the socket is broken; the next poll() sees that and reconnects
		proto_send(sched_fd, MSG_NODES, NULL, 0);
		return true;
	}

	printf("[Client] Unknown command '%s'.\n", words[0]);
	return false;
}

// runs the complete lines typed so far, stopping at a command that waits for its reply
static void run_input(void) {
	size_t start = 0;

	for (size_t i = 0; i < input_len && !waiting; i++) {
		if (input[i] != '\n')
			continue;
		input[i] = '\0';
		waiting = run_command(input + start);
		start = i + 1;
		if (!waiting)
			show_prompt();
	}
	memmove(input, input + start, input_len - start);
	input_len -= start;
}

// returns false if stdin was closed
static bool read_input(void) {
	ssize_t n = read(STDIN_FILENO, input + input_len, sizeof(input) - 1 - input_len);
	if (n <= 0)
		return false;
	input_len += (size_t)n;

	run_input();

	if (input_len == sizeof(input) - 1) {
		printf("\n[Client] Line too long, ignored.\n");
		input_len = 0;
		show_prompt();
	}
	return true;
}

// returns false if the payload doesn't parse
static bool handle_message(uint32_t type, const uint8_t *payload, size_t len) {
	struct reader r;
	reader_init(&r, payload, len);

	if (type == MSG_REPLY) {
		reader_u32(&r); // the status; the text already says what happened
		const uint8_t *text;
		size_t text_len = reader_bytes(&r, &text);
		if (r.failed)
			return false;
		if (!waiting) {
			printf("\n[Client] Ignoring a reply to no command.\n");
			show_prompt();
			return true;
		}

		if (text_len > 0) {
			fwrite(text, 1, text_len, stdout);
			printf("\n");
		}
		waiting = false;
		show_prompt();
		run_input(); // lines typed while we waited
		return true;
	}

	printf("\n[Client] Ignoring unexpected message type %u.\n", type);
	show_prompt();
	return true;
}

// the connection dropped: log back in without asking for the name, or give up
static bool reconnect(void) {
	close(sched_fd);
	printf("\n[Client] Lost connection to the scheduler.\n");
	if (waiting) {
		// resending could run a command twice, e.g. submit the same job again
		printf("[Client] The last command may or may not have gone through. Check, or run it again.\n");
		waiting = false;
	}

	sched_fd = conn_reconnect(config);
	if (sched_fd < 0) {
		fprintf(stderr, "[Client] Error: could not reach the scheduler after %d retries, giving up.\n", RECONNECT_RETRIES);
		return false;
	}
	show_prompt();
	run_input();
	return true;
}

// returns false if it had to give up on the scheduler
bool prompt_run(int fd, const struct config *cfg) {
	config = cfg;
	sched_fd = fd;

	show_prompt();
	for (;;) {
		struct pollfd pfds[2];
		nfds_t n = 1;

		pfds[0].fd = sched_fd;
		pfds[0].events = POLLIN;
		pfds[0].revents = 0;
		// typed lines stay in stdin until the reply arrives
		if (!waiting) {
			pfds[1].fd = STDIN_FILENO;
			pfds[1].events = POLLIN;
			pfds[1].revents = 0;
			n = 2;
		}

		if (poll(pfds, n, -1) < 0) {
			if (errno == EINTR)
				continue;
			fprintf(stderr, "[Client] Error: poll failed: %s\n", strerror(errno));
			close(sched_fd);
			return false;
		}

		if (pfds[0].revents != 0) {
			uint32_t type;
			uint8_t *payload;
			size_t len;

			bool ok = proto_recv(sched_fd, &type, &payload, &len) == 0;
			if (ok) {
				ok = handle_message(type, payload, len);
				if (!ok)
					printf("\n[Client] Error: the scheduler sent a message that doesn't parse (type %u).\n", type);
				free(payload);
			}
			if (!ok) {
				if (!reconnect())
					return false;
				continue;
			}
		}

		if (n == 2 && pfds[1].revents != 0 && !read_input()) {
			printf("\n");
			break;
		}
	}

	close(sched_fd);
	return true;
}
