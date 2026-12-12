/* SPDX-License-Identifier: GPL-2.0 */
/* Copyright (C) 2026 Qais Yousef */
#ifndef __QOS_COOKIE_H
#define __QOS_COOKIE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

struct sched_qos_cookie;

void init_qos_cookie(void);
void deinit_qos_cookie(void);

bool add_global_cookie(const char *qos_type, const char *name);

void destroy_cookie_list(void *list);
bool append_cookie(void **list, const char *qos_type, const char *name, bool is_global);

void *create_instance_cookie_registry(void *local_cookies, pid_t tgid, const char *cmdline);
void destroy_instance_cookie_registry(void *registry);

size_t resolve_cookies(void *instance_registry, void *cookies, pid_t tgid, const char *cmdline,
		       struct sched_qos_cookie *sched_qos_cookies, size_t max_cookies);

#endif /* __QOS_COOKIE_H */
