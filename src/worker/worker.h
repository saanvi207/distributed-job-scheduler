#ifndef WORKER_H
#define WORKER_H

#include <dirent.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>

#ifdef __APPLE__
#include <libproc.h>
#include <mach/mach.h>
#endif

#include "common.h"

#include "config.h"
#include "conn.h"
#include "hostinfo.h"
#include "jobs.h"
#include "loop.h"

#endif
