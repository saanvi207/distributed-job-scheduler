#include "client.h"

int main(int argc, char *argv[]) {
	struct config cfg;

	if (!config_parse(argc, argv, &cfg)) {
		config_usage(argv[0]);
		return EXIT_FAILURE;
	}

	// a closed scheduler socket must give us EPIPE, not kill the client
	signal(SIGPIPE, SIG_IGN);

	int fd = conn_open(&cfg);
	if (fd < 0)
		return EXIT_FAILURE;

	if (!cfg.has_username) {
		if (!login_prompt_username(cfg.username)) {
			printf("\n");
			close(fd);
			return EXIT_FAILURE;
		}
		cfg.has_username = true;
	}

	if (!login_send_hello(fd, cfg.username)) {
		fprintf(stderr, "[Client] Error: lost connection to scheduler: %s\n", strerror(errno));
		close(fd);
		return EXIT_FAILURE;
	}
	// todo: wait for the scheduler to accept the login
	printf("Logged in as %s.\n", cfg.username);

	// todo: client> prompt
	close(fd);
	return EXIT_SUCCESS;
}
