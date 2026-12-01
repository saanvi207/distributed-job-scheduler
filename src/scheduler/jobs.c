#include "scheduler.h"

// grows as jobs are submitted and keeps finished jobs for status; job N is jobs[N - 1]
static struct job *jobs = NULL;
static int job_count = 0;
static int job_cap = 0;

// returns NULL if out of memory; the pointer is only valid until the next job_add, which may move the table
struct job *job_add(void) {
	if (job_count == job_cap) {
		int cap = 64;
		if (job_cap > 0)
			cap = job_cap * 2;
		struct job *grown = realloc(jobs, (size_t)cap * sizeof(*jobs));
		if (grown == NULL)
			return NULL;
		jobs = grown;
		job_cap = cap;
	}

	struct job *j = &jobs[job_count];
	memset(j, 0, sizeof(*j));
	job_count++;
	j->id = job_count;
	return j;
}

struct job *job_find(int id) {
	if (id < 1 || id > job_count)
		return NULL;
	return &jobs[id - 1];
}

int jobs_total(void) {
	return job_count;
}

int jobs_queued(void) {
	int n = 0;

	for (int i = 0; i < job_count; i++) {
		if (jobs[i].state == JOB_QUEUED)
			n++;
	}
	return n;
}

// a worker went DEAD: each job it was running is LOST, then QUEUED again, or FAILED_PERMANENT after its last attempt
void jobs_rescue(int worker_id) {
	for (int i = 0; i < job_count; i++) {
		struct job *j = &jobs[i];
		if (j->state != JOB_RUNNING || j->worker_id != worker_id)
			continue;

		if (j->attempts >= MAX_ATTEMPTS) {
			j->state = JOB_FAILED_PERMANENT;
			log_line("Job %d RUNNING -> LOST -> FAILED_PERMANENT (attempt %d of %d)", j->id, j->attempts, MAX_ATTEMPTS);
			// todo (events): tell the owner
			continue;
		}

		// it keeps its place (job ID order) and the aging it had reached; time spent running isn't waiting.
		// it goes back even when the queue is full: the spec never drops a job the scheduler requeues itself
		j->state = JOB_QUEUED;
		j->worker_id = 0;
		j->queued_ms = now_ms() - j->waited_ms;
		log_line("Job %d RUNNING -> LOST -> QUEUED (attempt %d of %d)", j->id, j->attempts, MAX_ATTEMPTS);
		// todo (events): tell the owner
	}
}

const char *job_state_name(enum job_state state) {
	switch (state) {
	case JOB_WAITING:
		return "WAITING";
	case JOB_QUEUED:
		return "QUEUED";
	case JOB_RUNNING:
		return "RUNNING";
	case JOB_COMPLETED:
		return "COMPLETED";
	case JOB_FAILED:
		return "FAILED";
	case JOB_CANCELLED:
		return "CANCELLED";
	case JOB_LOST:
		return "LOST";
	case JOB_FAILED_PERMANENT:
		return "FAILED_PERMANENT";
	}
	return "UNKNOWN";
}
