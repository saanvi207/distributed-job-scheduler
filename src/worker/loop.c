#include "worker.h"

static bool prompt_shown = false;
static bool stdin_open = true;

static void show_prompt(void) {
	printf("worker> ");
	fflush(stdout);
	prompt_shown = true;
}

// a log line must not start on the same line as a waiting prompt
void prompt_hide(void) {
	if (prompt_shown) {
		printf("\n");
		fflush(stdout);
		prompt_shown = false;
	}
}

// after log lines: show the prompt again if commands can still be typed
void prompt_restore(void) {
	if (stdin_open && !prompt_shown)
		show_prompt();
}

static void run_command(const char *line) {
	if (strcmp(line, "drain") == 0)
		log_line("Draining isn't available yet."); // todo (9): drain
	else
		log_line("Unknown command '%s'. The only command is 'drain'.", line);
}

static void read_commands(void) {
	static char input[256];
	static size_t input_len = 0;

	ssize_t n = read(STDIN_FILENO, input + input_len, sizeof(input) - 1 - input_len);
	if (n <= 0) {
		// stdin closed (e.g. started with < /dev/null): no more commands, but keep working
		stdin_open = false;
		prompt_hide();
		return;
	}
	input_len += (size_t)n;

	size_t start = 0;
	for (size_t i = 0; i < input_len; i++) {
		if (input[i] != '\n')
			continue;
		input[i] = '\0';
		// pressing Enter already ended the prompt's line
		prompt_shown = false;
		if (input[start] != '\0')
			run_command(input + start);
		show_prompt();
		start = i + 1;
	}
	memmove(input, input + start, input_len - start);
	input_len -= start;

	if (input_len == sizeof(input) - 1) {
		prompt_hide();
		log_line("Command too long, ignored.");
		input_len = 0;
		show_prompt();
	}
}

// wake up for the job checks, or for the next heartbeat if that comes first
static int poll_timeout_ms(long last_heartbeat_ms) {
	long wait = last_heartbeat_ms + HEARTBEAT_MS - now_ms();
	if (wait < 0)
		return 0;
	if (wait > WORKER_TICK_MS)
		return WORKER_TICK_MS;
	return (int)wait;
}

static bool send_heartbeat(int fd, int cores) {
	struct buf b;

	buf_init(&b);
	buf_put_u32(&b, (uint32_t)hostinfo_cpu_load(cores));
	buf_put_u32(&b, (uint32_t)jobs_count());
	int rc = buf_send(fd, MSG_HEARTBEAT, &b);
	buf_free(&b);
	return rc == 0;
}

// returns when the connection to the scheduler is lost; cores is what this worker offers
void loop_run(int fd, int cores) {
	// we just registered, so the first heartbeat is due one interval from now
	long last_heartbeat_ms = now_ms();
	hostinfo_cpu_start();

	if (stdin_open)
		show_prompt();

	for (;;) {
		struct pollfd pfds[2];
		nfds_t n = 1;

		pfds[0].fd = fd;
		pfds[0].events = POLLIN;
		pfds[0].revents = 0;
		if (stdin_open) {
			pfds[1].fd = STDIN_FILENO;
			pfds[1].events = POLLIN;
			pfds[1].revents = 0;
			n = 2;
		}

		if (poll(pfds, n, poll_timeout_ms(last_heartbeat_ms)) < 0) {
			if (errno == EINTR)
				continue;
			prompt_hide();
			log_line("Error: poll failed: %s", strerror(errno));
			break;
		}

		if (pfds[0].revents != 0) {
			uint32_t type;
			uint8_t *payload;
			size_t len;

			if (proto_recv(fd, &type, &payload, &len) < 0) {
				prompt_hide();
				log_line("Lost connection to the scheduler.");
				break;
			}
			if (type != MSG_BINARY_CHUNK)
				prompt_hide();
			bool ok = true;
			if (type == MSG_JOB_ASSIGN)
				ok = jobs_assign(fd, payload, len);
			else if (type == MSG_BINARY_CHUNK)
				ok = jobs_file(fd, payload, len);
			else if (type == MSG_JOB_KILL)
				ok = jobs_kill(fd, payload, len);
			else
				log_line("Ignoring unexpected message type %u", type);
			free(payload);
			if (!ok) {
				log_line("Error: the scheduler sent a job that doesn't parse; reconnecting.");
				break;
			}
			prompt_restore();
		}

		if (n == 2 && pfds[1].revents != 0)
			read_commands();

		jobs_check(fd);

		if (now_ms() - last_heartbeat_ms >= HEARTBEAT_MS) {
			if (!send_heartbeat(fd, cores)) {
				prompt_hide();
				log_line("Lost connection to the scheduler.");
				break;
			}
			last_heartbeat_ms = now_ms();
		}
	}

	close(fd);
}
