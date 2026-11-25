#ifndef PROTO_H
#define PROTO_H

// frame: u32 type, u32 payload length (both big-endian), then the payload
// strings in a payload are a u32 length followed by the bytes, no NUL

enum msg_type {
	MSG_HELLO = 1,   // client -> scheduler: str username, the first message
	MSG_HELLO_OK,    // scheduler -> client: empty, the login was accepted
	MSG_REGISTER,    // worker -> scheduler: u32 cores, u32 ram_mb, u32 gpus, the first message
	MSG_REGISTER_OK, // scheduler -> worker: u32 worker_id
};

#endif
