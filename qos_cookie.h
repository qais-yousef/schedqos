/* SPDX-License-Identifier: GPL-2.0 */
/* Copyright (C) 2026 Qais Yousef */
#ifndef __QOS_COOKIE_H
#define __QOS_COOKIE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

struct sched_qos_cookie;

void destroy_cookie_def_list(void *list);
bool append_cookie_def(void **list, const char *qos_type, const char *name);

void *create_instance_cookie_registry(void *local_cookie_defs, pid_t tgid, const char *cmdline);
void destroy_instance_cookie_registry(void *registry);

size_t resolve_instance_cookies(void *registry, void *cookie_defs, pid_t tgid, const char *cmdline,
				struct sched_qos_cookie *cookies, size_t max_cookies);

#endif /* __QOS_COOKIE_H */
