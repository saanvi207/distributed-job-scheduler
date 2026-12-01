#ifndef PROTO_H
#define PROTO_H

// frame: u32 type, u32 payload length (both big-endian), then the payload
// strings in a payload are a u32 length followed by the bytes, no NUL

enum msg_type {
	MSG_HELLO = 1,    // client -> scheduler: str username, the first message
	MSG_HELLO_OK,     // scheduler -> client: empty, the login was accepted
	MSG_REGISTER,     // worker -> scheduler: u32 cores, u32 ram_mb, u32 gpus, the first message
	MSG_REGISTER_OK,  // scheduler -> worker: u32 worker_id
	MSG_NODES,        // client -> scheduler: empty, asks for the worker list
	MSG_REPLY,        // scheduler -> client: u32 status (enum reply_status), str text to print; one per command
	MSG_SUBMIT,       // client -> scheduler: str path, u32 cores, u32 ram_mb, u32 time_s, u32 prio, u32 gpus
	MSG_STATUS,       // client -> scheduler: u32 job_id
	MSG_JOB_ASSIGN,   // scheduler -> worker: u32 job_id, str name, str hash, u64 size, u32 cached, u32 ram_mb, u32 time_s
	MSG_HEARTBEAT,    // worker -> scheduler: u32 cpu_load (0-100), u32 number of jobs it has; sent every HEARTBEAT_MS
	MSG_JOB_OUTPUT,   // worker -> scheduler: u32 job_id, bytes new output from output.log
	MSG_JOB_DONE,     // worker -> scheduler: u32 job_id, u32 completed (1) or failed (0), str diagnosis
	MSG_EVENT,        // scheduler -> client: str text, printed as "[Event] <text>"; can arrive at any time
	MSG_BINARY_CHUNK, // scheduler -> worker: u32 job_id, bytes the next piece of the program file (up to BINARY_CHUNK_SIZE)
	MSG_CANCEL,       // client -> scheduler: u32 job_id
	MSG_JOB_KILL,     // scheduler -> worker: u32 job_id, u32 reason (enum kill_reason); the worker answers with JOB_DONE
};

// why the scheduler wants a running job killed
enum kill_reason {
	KILL_CANCEL,
};

// the text of an OK reply to SUBMIT is just the new job ID, e.g. "7"
enum reply_status {
	REPLY_OK,
	REPLY_ERROR,
	REPLY_QUEUE_FULL,
};

#endif
