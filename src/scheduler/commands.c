#include "scheduler.h"

// appends one formatted piece to a reply's text
static void text_add(struct buf *text, const char *fmt, ...) {
	char line[256];
	va_list ap;

	va_start(ap, fmt);
	int n = vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	if (n < 0) {
		text->failed = true;
		return;
	}
	if ((size_t)n >= sizeof(line))
		n = (int)sizeof(line) - 1;
	buf_put_raw(text, line, (size_t)n);
}

static void send_reply(struct conn *c, enum reply_status status, const struct buf *text) {
	struct buf b;

	buf_init(&b);
	buf_put_u32(&b, (uint32_t)status);
	buf_put_bytes(&b, text->data, text->len);
	if (text->failed || b.failed)
		log_line("Error: out of memory building a reply for client '%s'", c->user);
	else
		conn_send(c, MSG_REPLY, b.data, b.len);
	buf_free(&b);
}

// DEAD workers are listed too, so you can see which ones died
void cmd_nodes(struct conn *c) {
	struct buf text;

	buf_init(&text);
	text_add(&text, "--- Cluster Status ---\n");
	text_add(&text, "%-6s%-11s%-20s%-18s%-18s%s\n", "ID", "Status", "Cores (Free/Total)", "RAM (Free/Total)", "GPU (Free/Total)", "Jobs");

	// in ID order: a reused table slot is out of order otherwise
	int last_id = 0;
	for (;;) {
		struct worker *w = NULL;
		for (int i = 0; i < MAX_WORKERS; i++) {
			if (workers[i].used && workers[i].id > last_id && (w == NULL || workers[i].id < w->id))
				w = &workers[i];
		}
		if (w == NULL)
			break;
		last_id = w->id;

		// todo (4B): free counts and running jobs once jobs take up resources
		char cores[32];
		char ram[32];
		char gpus[32];
		snprintf(cores, sizeof(cores), "%d / %d", w->cores, w->cores);
		snprintf(ram, sizeof(ram), "%d / %d", w->ram_mb, w->ram_mb);
		snprintf(gpus, sizeof(gpus), "%d / %d", w->gpus, w->gpus);
		text_add(&text, "%-6d%-11s%-20s%-18s%-18s%d\n", w->id, worker_state_name(w->state), cores, ram, gpus, 0);
	}
	if (last_id == 0)
		text_add(&text, "(no workers)\n");

	text_add(&text, "----------------------");
	send_reply(c, REPLY_OK, &text);
	buf_free(&text);
}
