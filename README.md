# Distributed Job Scheduler

A distributed job scheduler written from scratch in C. Clients submit programs with CPU, memory and time limits. A central scheduler picks a worker machine for each one, sends the program over TCP, streams its output back, and recovers its jobs if a worker dies.

It uses only POSIX and OS APIs, plus one small bundled SHA-256 implementation, and runs on Linux and macOS. Built by a team of three as an Operating Systems course project.

## Features

**Scheduling**
- FIFO and PRIORITY modes, with aging so that low-priority jobs don't starve
- Load-aware placement: prefers idle workers, then ones that already have the program cached
- Preemption of jobs marked `-preemptible` when a priority 1 job needs the room
- Fair share: a user running jobs on more than half of the cluster's cores is skipped while others are waiting
- Job dependencies, job groups and recurring jobs

**Fault tolerance**
- Heartbeats every 2 s; a silent worker becomes SUSPECTED, then DEAD, and its jobs are requeued (up to 3 attempts)
- Checkpoints: a job that saves its state resumes from there after a crash or a migration
- `migrate` moves a running job to another worker, and `drain` retires a worker without losing its jobs
- Workers and clients find the scheduler by UDP discovery and reconnect after a dropped connection

**Running jobs**
- Each job runs in its own folder and process group, as an unprivileged user when the worker runs as root
- Memory, process-count and wall-clock limits, with a clear reason when a job is killed or crashes
- Live output with `logs -f`, plus memory, page-fault and CPU-time figures in `status`
- Programs are checked by SHA-256 and kept in an LRU cache on each worker

## Architecture

```text
 +----------+                 +---------------+                 +----------+   fork/exec
 | client 1 |<---- TCP ------>|   scheduler   |<---- TCP ------>| worker 1 |-------------> jobs
 +----------+  commands,      |               |  programs,      +----------+
 +----------+  replies,       | queue, crons, |  heartbeats,    +----------+
 | client N |  events, logs   | worker table  |  output,        | worker N |-------------> jobs
 +----------+<--------------->|               |  checkpoints    +----------+
                              +---------------+<--------------->
```

Each program is a single-threaded `poll()` event loop. They exchange length-prefixed binary messages, defined in [include/proto.h](include/proto.h).

| Path | Contents |
|---|---|
| [src/scheduler/](src/scheduler/) | Queue, placement, preemption, dependencies, crons, worker tracking |
| [src/worker/](src/worker/) | Running and limiting jobs, program cache, checkpoints, resource usage |
| [src/client/](src/client/) | Interactive prompt and commands |
| [include/](include/) | Shared code: protocol, networking, discovery, logging, limits |
| [lib/](lib/) | Third-party SHA-256 by Brad Conte |
| [sample_test/](sample_test/) | Sample jobs and a walkthrough of each feature |

## Quick start

You need `make` and a C compiler with C23 (or `-std=c2x`) support: GCC 9+ or Clang 9+.

```sh
make                  # builds scheduler, worker and client in the project root
make -C sample_test   # builds the sample jobs
```

Then use one terminal for each program:

```sh
./scheduler 8080 PRIORITY                             # or FIFO
sudo ./worker 127.0.0.1 8080 -cores 2 -ram 1024
./client 127.0.0.1 8080 -user alice
```

At the `client>` prompt:

```text
nodes
submit ./sample_test/long -cores 1 -ram 50 -time 20 -prio 2
logs 1 -f
```

Workers can run on other machines on the network. Run clients on the scheduler's machine, because the scheduler opens submitted programs by their absolute path.

Other targets: `make scheduler`, `make worker`, `make client`, `make clean`, and `make format` (needs clang-format 18+).

## Example: moving a running job

`counter` counts up and saves its progress as it goes. Here it is moved between two workers (output trimmed):

```text
client> submit ./sample_test/counter -cores 1 -ram 50 -time 120 -prio 2
[Client] Job ID assigned: 1
[Event] Job 1 RUNNING on Worker 1001.
client> migrate 1
[Client] Migrating Job 1 off Worker 1001. It will resume from checkpoint #2.
[Event] Job 1 stopped on Worker 1001 and moved back to QUEUED; it resumes from checkpoint #2.
[Event] Job 1 RUNNING on Worker 1002.
client> logs 1
...
step 12
step 13
--- migrated off Worker 1001 ---
RESUMED from saved step 10
step 10
step 11
```

A job supports this by writing its state to `$OSN_CHECKPOINT_DIR/state` and reading it back when it starts. See [sample_test/src/counter.c](sample_test/src/counter.c).

## Commands

| Command | What it does |
|---|---|
| `submit <binary> <flags>` | Submit a job |
| `status <id>` | Show a job's state, resource use and latest checkpoint |
| `logs <id> [-f]` | Print a job's output; `-f` follows it live |
| `cancel <id>` | Cancel a job |
| `migrate <id>` | Move a running job off its worker |
| `nodes` | List the workers with their free resources and load |
| `crons` / `cancel-cron <id>` | List or stop recurring jobs |

| `submit` flag | Meaning |
|---|---|
| `-cores <n>` `-ram <MB>` `-time <sec>` `-prio <1-3>` | Required. Priority 1 is the highest. |
| `-gpu <n>` | GPUs to reserve |
| `-group <id>` | Put the job in a group |
| `-depends-on <ids,gN>` | Wait for these jobs or groups to complete |
| `-every <sec>` | Run repeatedly; can't be combined with `-depends-on` |
| `-preemptible` | Let a priority 1 job take this job's place |

On a worker, type `drain` or press Ctrl+C to finish its current jobs and leave.

## Team

Main areas by commit history:

- **Saanvi** ([saanvi207](https://github.com/saanvi207)): command protocol and client command loop, `submit` and `status`, FIFO/PRIORITY scheduling with aging, initial job execution, checkpoints and migration, running jobs on macOS
- **Sanyam** (sanyamseac): project setup, connections, heartbeats and rescue, load-aware placement, job isolation and limits, cancel, logs, telemetry, draining
- **Athmeeya** (Athmeeya2006): scheduler startup and discovery replies, program transfer and hashing, events and job results, dependencies and groups, fair share, crons, preemption

---

The rest of this document covers usage details, design decisions and known limitations.

## Usage notes

- **Run the worker under `sudo`.** Without root, jobs run as your own user, with no `chown` and no `setuid`. The process limit (64) then counts all of your own processes, so a job that forks may fail at once.
- **Several workers on one machine:** give each its own `OSN_CACHE_DIR` using env vars. `OSN_CACHE_SIZE_MB` must be a whole number of at least 1, or the worker refuses to start.
- **Cached programs** are stored as `<sha256>-<name>` in the cache folder.
- **`<binary>`:**
  - A path containing `/` is a file that the scheduler sends to the worker.
  - A bare name always runs from the worker's `PATH`, even if a file with that name exists in the current directory. So submit `./hello`, not `hello`.
- **Stopping a worker:**
  - Ctrl+C on a worker drains it, the same as `drain`.
  - To kill it, use `kill <pid>`. The worker kills its jobs and exits, and the scheduler marks it SUSPECTED, then DEAD.
- **Limits and timings** are all `#define`s in [include/common.h](include/common.h).

## Design decisions

### General

- **Concurrency:** every program is a single-threaded `poll()` event loop. The scheduler hashes program files in forked child processes, at most 4 at once, so its loop never blocks on a large file.
- **Slow peers:** a client or worker with more than 4 MB of unsent data is disconnected.
- **Users:** several logins with the same username are one user. They share jobs, events and the fair-share quota.
- **Permissions:**
  - Only a job's owner can `cancel`, `logs` or `migrate` it, or `cancel-cron` a template.
  - Anyone can see any job's `status`.
- **Client:**
  - It runs one command at a time. Lines typed while it waits for a reply run afterwards.
  - An invalid `-user` exits with a usage message instead of prompting.

### Connecting

- **At startup:** a worker or client that can't connect, after both discovery and the fallback, exits.
- **After a dropped connection:**
  - Both retry 8 times, waiting 0.5 s and then doubling the wait up to 64 s.
  - They run discovery again each time, then give up.
  - Ctrl+C on a worker that is reconnecting quits at once.
- **Worker IDs** start at 1001 and are never reused. The table holds 128 workers; when it is full, the oldest DEAD worker's slot is reused.

### Heartbeats and rescue

- **When a worker is declared SUSPECTED or DEAD:**
  - A heartbeat counts as missed 0.5 s after it was due, so a silent worker is SUSPECTED at 2.5 s and DEAD at 6.5 s.
  - A closed connection follows the same timeline instead of going DEAD at once.
  - When a worker goes DEAD, the scheduler closes its connection. A frozen worker that wakes up therefore registers again with a new ID.
- **CPU load** is not `getloadavg()`, which reacts too slowly.
  - It is the machine's busy CPU time over the last 2 s heartbeat window, as a share of the cores the worker offers.
  - It comes from `/proc/stat` on Linux and `host_statistics()` on macOS.
- **LOST** is only logged (`RUNNING -> LOST -> QUEUED`), never stored as a state.
- **Rescued jobs:**
  - A rescued job keeps its place in the queue and the aging it had reached.
  - Its output gets a `--- attempt N (Worker M died) ---` line.

### Queue and scheduling

- **The 1024 limit:**
  - It counts QUEUED jobs only.
  - When the queue is full, every submit is refused, WAITING ones too, and a cron run is skipped and logged.
  - Jobs the scheduler puts back itself still go in, and so do WAITING jobs whose dependencies have finished.
- **Hashing first:** a job is only tried once its program has been hashed. FIFO waits for the hash; PRIORITY moves on to the next job.
- **Aging** counts only time spent QUEUED, and it carries over across requeues.
- **Tiebreak:** after the main tiebreaks (idle, cached, CPU, jobs), the lower worker ID wins.

### Running jobs

- **Job folder:** the worker, not the child, creates `/tmp/osn_job_<id>`, copies the program in and creates `output.log` before forking. The child then does `chdir`, `chown` and the rest of the setup steps, in order.
- **Process groups:** each job runs in its own process group, and every kill is `kill(-pid, SIGKILL)`, so the job's children die with it.
- **`-ram`:**
  - The worker checks each job's resident memory every 500 ms, on Linux and macOS alike, and kills it with "Memory limit exceeded".
  - `RLIMIT_AS` is 2 × `-ram`, and only a backstop. At exactly `-ram`, allocations would fail before the job got near the limit, so a job that ignores failed `malloc`s (like `sample_test/leak`) would never be killed.
  - `RLIMIT_AS` isn't set at all on macOS, which refuses to lower it.
- **Wall clock:** the deadline starts at fork, so the time spent transferring the program doesn't count.
- **Exit codes:**
  - Exit 126 means the setup before `exec` failed; the reason is in the job's output.
  - Any `execvp` failure is exit 127, reported as "command not found".
- **Cleanup:** the job folder is deleted after the last output and checkpoint are sent, just before the final report.

### Cancel, logs, dependencies

- **Cancelling a RUNNING job** marks it CANCELLED as soon as the kill is sent. Its cores and RAM stay booked until the worker confirms the job has stopped.
- **`logs -f`:**
  - On a QUEUED job, it follows the job until it ends, even through requeues.
  - Each connection can follow one job at a time.
- **Dependencies:** depending on a job that has already failed or been cancelled gives a job that is CANCELLED at once, not a rejection.

### Draining

- A DRAINING worker never turns SUSPECTED.
- Once it has drained, it disappears from `nodes`.
- If it disconnects while it still has jobs, it goes DEAD on the normal timeline and its jobs are rescued.

### Preemption

- **Who can preempt:** only a job *submitted* with priority 1; reaching priority 1 by aging doesn't count. Preemption also works under FIFO, when that job is at the head of the queue.
- **Choosing victims:**
  - The scheduler picks the worker that needs the fewest victims.
  - It takes victims lowest priority first, then newest first.
  - It then drops any victim that isn't needed. So it can kill one higher-priority job instead of two lower-priority ones.
- **Kept room:** until the priority 1 job starts, the worker it preempted on is kept for it. Jobs after it in a pass can't use that worker; jobs before it (older, or aged to priority 1) still come first.

### Cron

- If the timer falls behind, the missed runs are skipped instead of being started in a burst.

### Caching

- **Hashing:** a program file is hashed again if its size or modification time has changed.
- **The scheduler's view** of a worker's cache is exactly what the worker last reported: at registration, and after each store and eviction.
- **Storing:** a program arrives as `.part_<job id>` and is renamed into the cache only once its SHA-256 matches. Leftover `.part_` files are deleted at startup.
- **LRU:**
  - "Used" means the file's modification time, which is set whenever a job starts from it, so the order survives a restart.
  - Eviction also runs at startup.
  - If only protected files are left, the cache stays over its limit.
- **A program the scheduler can't read at submit** is rejected, instead of being run by path as the course spec says. The worker wouldn't have that file either.
- **A program that changed or became unreadable** by the time a resend is needed: the job is requeued without costing an attempt, and the program is hashed again.

### Checkpoints

- **Numbering:** the scheduler numbers checkpoints itself, so the numbers continue across workers.
- **What gets sent:** only a regular file with a single link, owned by the job's user and at most 64 KB. This stops a job from making the root worker send some other file through a symlink.
- **After `migrate`:**
  - The job goes back to QUEUED only once the worker confirms it has stopped, so a checkpoint written on SIGTERM arrives first.
  - Any exit after a migrate counts as a migration, even exit 0.
  - If the worker dies during a migrate, that costs an attempt.

## Known bugs and limitations

- **A worker killed with `kill -9`** can't kill its jobs. They keep running as orphans while their rescued copies run on another worker. Every other way of stopping a worker kills its jobs first.
- **The worker receives each message with a blocking read,** so it waits for a whole 512 KB `BINARY_CHUNK` to arrive. A heartbeat that falls due during that wait goes out late. On a link slower than about 8 Mbps the worker can turn SUSPECTED during a transfer, and below about 1 Mbps it can turn DEAD.
- **A job that prints very fast stalls the worker.** Every 500 ms the worker reads and sends a job's new output until it has caught up, so a job like `yes` keeps it busy. Heartbeats go out late (the worker can turn SUSPECTED, or DEAD on a slow link) and its other checks wait. Nothing limits the size of `output.log` either: `yes` fills a 4 GB `/tmp` in a few seconds.
- **A cancelled or preempted job loses its last output.** The worker kills it without a final read of `output.log`, so whatever it wrote in the last 500 ms or so is never sent.

## AI usage

- Sanyam: https://claude.ai/share/be76eb3e-c462-4dcc-9c04-f9d157793eaa
- Saanvi: https://claude.ai/share/0570ed5a-2621-4104-8265-5b94ae87f068
- Athmeeya: https://share.gemini.google/UEf5u8qZBd2y
- After the course ended, this README was reorganised and expanded with Claude Code.
