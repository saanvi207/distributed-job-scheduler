#include "client.h"

// todo: commands (Section 3)
static void run_command(const char *line) {
	printf("[Client] Unknown command '%s'.\n", line);
}

static void show_prompt(void) {
	printf("client> ");
	fflush(stdout);
}

// returns false if it had to give up on the scheduler
bool prompt_run(int fd, const struct config *cfg) {
	char input[1024];
	size_t input_len = 0;

	show_prompt();
	for (;;) {
		struct pollfd pfds[2];
		pfds[0].fd = STDIN_FILENO;
		pfds[0].events = POLLIN;
		pfds[0].revents = 0;
		pfds[1].fd = fd;
		pfds[1].events = POLLIN;
		pfds[1].revents = 0;

		if (poll(pfds, 2, -1) < 0) {
			if (errno == EINTR)
				continue;
			fprintf(stderr, "[Client] Error: poll failed: %s\n", strerror(errno));
			close(fd);
			return false;
		}

		if (pfds[1].revents != 0) {
			uint32_t type;
			uint8_t *payload;
			size_t len;

			if (proto_recv(fd, &type, &payload, &len) < 0) {
				close(fd);
				printf("\n[Client] Lost connection to the scheduler.\n");
				fd = conn_reconnect(cfg);
				if (fd < 0) {
					fprintf(stderr, "[Client] Error: could not reach the scheduler after %d retries, giving up.\n", RECONNECT_RETRIES);
					return false;
				}
				show_prompt();
				continue;
			}
			// nothing to handle yet: replies and events come with the commands
			free(payload);
		}

		if (pfds[0].revents != 0) {
			ssize_t n = read(STDIN_FILENO, input + input_len, sizeof(input) - 1 - input_len);
			if (n <= 0) {
				printf("\n");
				break;
			}
			input_len += (size_t)n;

			size_t start = 0;
			for (size_t i = 0; i < input_len; i++) {
				if (input[i] != '\n')
					continue;
				input[i] = '\0';
				if (input[start] != '\0')
					run_command(input + start);
				show_prompt();
				start = i + 1;
			}
			memmove(input, input + start, input_len - start);
			input_len -= start;

			if (input_len == sizeof(input) - 1) {
				printf("\n[Client] Line too long, ignored.\n");
				input_len = 0;
				show_prompt();
			}
		}
	}

	close(fd);
	return true;
}
